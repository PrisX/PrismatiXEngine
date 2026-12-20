import assert from "node:assert/strict";
import test from "node:test";

import {dataFieldOptions, dataFieldTexts, dataOptionsProblems, ENGINE_VERSION, extensionApiAcceptance, extensionBundleEntry, extensionTypeDeclarations, extensionUsesTypeScript, stockUiSlots, uiSlotPattern,
  validateDocument} from "../src/index.js";
import type {ExtensionManifest} from "../src/index.js";

const safety = {
  previewSafe: true,
  deterministic: true,
  seekSafe: true,
  rollbackSafe: true,
} as const;

function manifest(overrides: Partial<ExtensionManifest> = {}): ExtensionManifest {
  return {
    format: "PrismatiXExtension",
    schemaRevision: 1,
    language: "javascript",
    id: "contract-test",
    version: "1.0.0",
    requiredEngineVersion: "^0.1.0",
    entry: "extension.js",
    capabilities: ["runtime"],
    commands: [],
    actions: [],
    ...overrides,
  };
}

test("extension declarations may inherit a manifest safety contract", () => {
  const value = manifest({
    safety,
    commands: [{
      id: "safe-command",
      rollback: "reversible",
      parameters: [],
    }],
    actions: [{
      id: "safe-action",
      parameters: [],
    }],
  });

  const result = validateDocument<ExtensionManifest>("extension", value, "Extensions/test.pxextension");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
});

test("extension declarations without local or inherited safety fail authoring validation", () => {
  const value = manifest({
    commands: [{
      id: "unsafe-command",
      rollback: "boundary",
      parameters: [],
    }],
  });

  const result = validateDocument<ExtensionManifest>("extension", value, "Extensions/test.pxextension");
  assert.equal(result.valid, false);
  assert.ok(result.diagnostics.some((diagnostic) => diagnostic.code === "PXSDKSEM1109"));
});

test("declaration-level safety remains valid without manifest-level safety", () => {
  const value = manifest({
    commands: [{
      id: "locally-safe-command",
      rollback: "transient",
      safety,
      parameters: [],
    }],
  });

  const result = validateDocument<ExtensionManifest>("extension", value, "Extensions/test.pxextension");
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
});

test("extension ES modules are explicit, path-safe JavaScript inputs", () => {
  const valid = validateDocument<ExtensionManifest>("extension", manifest({
    modules: ["lib/messages.js", "lib/runtime.js"],
  }), "Extensions/test.pxextension");
  assert.equal(valid.valid, true, JSON.stringify(valid.diagnostics));

  const invalid = validateDocument<ExtensionManifest>("extension", {
    ...manifest(),
    modules: ["../foreign.js"],
  }, "Extensions/test.pxextension");
  assert.equal(invalid.valid, false);
});

test("extension Action manifest rejects contracts the native catalog cannot register", () => {
  const invalid = validateDocument<ExtensionManifest>("extension", manifest({
    safety,
    actions: [{id: "bad.action", capabilities: ["audio"], parameters: [
      {name: "nothing", type: "null"},
      {name: "volume", type: "number", default: "loud"},
      {name: "mode", type: "integer", enum: [1, 2], editorHint: "enum"},
      {name: "media", type: "string", resourceFilter: "audio"},
    ]}],
  }), "Extensions/bad.pxextension");
  assert.equal(invalid.valid, false);
  for (const code of ["PXSDKSEM1114", "PXSDKSEM1115", "PXSDKSEM1116",
    "PXSDKSEM1117", "PXSDKSEM1118"])
    assert.ok(invalid.diagnostics.some((diagnostic) => diagnostic.code === code), code);
});

test("extension entry and modules may be TypeScript, not declarations or TSX", () => {
  const typescript = validateDocument<ExtensionManifest>("extension", manifest({
    language: "typescript", entry: "main.ts", modules: ["lib/util.ts", "lib/legacy.js"],
  }), "Extensions/test.pxextension");
  assert.equal(typescript.valid, true, JSON.stringify(typescript.diagnostics));
  const declaration = validateDocument<ExtensionManifest>("extension", manifest({entry: "types.d.ts"}),
    "Extensions/test.pxextension");
  assert.ok(declaration.diagnostics.some((diagnostic) => diagnostic.code === "PXSDKSEM1124"));
  const tsx = validateDocument<ExtensionManifest>("extension", manifest({entry: "main.tsx"}),
    "Extensions/test.pxextension");
  assert.equal(tsx.valid, false);
  // A JavaScript entry runs unbundled, so it cannot import TypeScript.
  const mixed = validateDocument<ExtensionManifest>("extension", manifest({modules: ["lib/util.ts"]}),
    "Extensions/test.pxextension");
  assert.ok(mixed.diagnostics.some((diagnostic) => diagnostic.code === "PXSDKSEM1125"));
});

test("extension type declarations follow the manifest", () => {
  const text = extensionTypeDeclarations(manifest({
    id: "typed", capabilities: ["runtime", "ui"], safety,
    commands: [{id: "game.raise", await: true, rollback: "reversible", displayName: "Raise */ it",
      parameters: [
        {name: "amount", type: "integer", required: true, range: {minimum: 0, maximum: 9}},
        {name: "mood", type: "string", enum: ["calm", "angry"], default: "calm"},
        {name: "note", type: "string"},
        {name: "art", type: "resource"},
      ]}],
    actions: [{id: "game.open", reentry: "ignoreWhileRunning", parameters: [
      {name: "at", type: "vec2", required: true}, {name: "tint", type: "color"}]}],
  }), "Content/Extensions/typed/typed.pxextension");
  assert.match(text, /import type \{Color, Rect, ResourceValue, RuntimeValue, Vec2Value\} from "@prisx\/prismatix-runtime";/u);
  assert.match(text, /readonly id: "typed";/u);
  assert.match(text, /readonly capabilities: "runtime" \| "ui";/u);
  assert.match(text, /"game\.raise": \{\n {6}readonly args: \{\n/u);
  assert.match(text, /readonly "amount": number;/u);
  assert.match(text, /readonly "mood": "calm" \| "angry";/u);
  assert.match(text, /readonly "note"\?: string;/u);
  assert.match(text, /readonly "art"\?: ResourceValue;/u);
  assert.match(text, /readonly await: true;\n {6}readonly rollback: "reversible";/u);
  assert.match(text, /readonly "at": Vec2Value;/u);
  assert.match(text, /readonly "tint"\?: Color;/u);
  assert.match(text, /readonly reentry: "ignoreWhileRunning";/u);
  assert.ok(text.includes(String.raw`Raise *\/ it`), "a description cannot end the comment");
  assert.equal(text, extensionTypeDeclarations(manifest({
    id: "typed", capabilities: ["runtime", "ui"], safety,
    commands: [{id: "game.raise", await: true, rollback: "reversible", displayName: "Raise */ it",
      parameters: [
        {name: "amount", type: "integer", required: true, range: {minimum: 0, maximum: 9}},
        {name: "mood", type: "string", enum: ["calm", "angry"], default: "calm"},
        {name: "note", type: "string"},
        {name: "art", type: "resource"},
      ]}],
    actions: [{id: "game.open", reentry: "ignoreWhileRunning", parameters: [
      {name: "at", type: "vec2", required: true}, {name: "tint", type: "color"}]}],
  }), "Content/Extensions/typed/typed.pxextension"), "generation is deterministic");
  assert.equal(extensionBundleEntry("src/main.ts"), "src/main.js");
  assert.equal(extensionUsesTypeScript({entry: "main.js", modules: ["a.ts"]}), true);
  assert.equal(extensionUsesTypeScript({entry: "main.js"}), false);
});

test("the network is declared by capability and by place, both or neither", () => {
  const check = (extra: Partial<ExtensionManifest>) =>
    validateDocument<ExtensionManifest>("extension", manifest(extra), "Extensions/net.pxextension");
  const valid = check({capabilities: ["runtime", "net"], net: {origins: ["https://api.example.com", "http://127.0.0.1:8080"]}});
  assert.equal(valid.valid, true, JSON.stringify(valid.diagnostics));
  const codes = (extra: Partial<ExtensionManifest>) => check(extra).diagnostics.map((item) => item.code);
  assert.ok(codes({capabilities: ["runtime", "net"]}).includes("PXSDKSEM1144"));
  assert.ok(codes({net: {origins: ["https://api.example.com"]}}).includes("PXSDKSEM1144"));
  // Whole https origins only; plain http only for this computer.
  for (const origin of ["https://api.example.com/v1", "http://example.com", "ftp://example.com", "https://API.example.com"])
    assert.equal(check({capabilities: ["runtime", "net"], net: {origins: [origin]}}).valid, false, origin);
});

test("slots name a screen's place; the stock screens' places are known", () => {
  const check = (extra: Partial<ExtensionManifest>) =>
    validateDocument<ExtensionManifest>("extension", manifest(extra), "Extensions/phone.pxextension");
  const valid = check({capabilities: ["runtime", "ui"], slots: [{slot: "hud.quick-menu", screen: "ui/Phone.tsx"},
    {slot: "journal.sidebar", screen: "ui/Side.pxui"}]});
  assert.equal(valid.valid, true, JSON.stringify(valid.diagnostics));
  assert.deepEqual(valid.diagnostics, [], "a place on a screen of the project's own is not checked");
  const codes = (extra: Partial<ExtensionManifest>) => check(extra).diagnostics.map((item) => item.code);
  assert.ok(codes({capabilities: ["runtime"], slots: [{slot: "hud.corner", screen: "ui/A.tsx"}]}).includes("PXSDKSEM1146"));
  for (const slot of [{slot: "hud", screen: "ui/A.tsx"}, {slot: "hud.Corner", screen: "ui/A.tsx"},
    {slot: "hud.corner", screen: "ui/A.js"}])
    assert.equal(check({capabilities: ["runtime", "ui"], slots: [slot]}).valid, false, JSON.stringify(slot));
  assert.ok(check({capabilities: ["runtime", "ui"], ui: {routes: {"slot.hud.corner.0": "ui/A.tsx"}}}).diagnostics
    .some((item) => item.code === "PXSDKSEM1142"), "routes starting slot. belong to slots");
  for (const stock of stockUiSlots) {
    assert.match(stock.id, uiSlotPattern);
    assert.deepEqual(Object.keys(stock.labels).sort(), ["en", "ja", "zh-CN", "zh-TW"]);
    assert.deepEqual(Object.keys(stock.descriptions).sort(), ["en", "ja", "zh-CN", "zh-TW"]);
  }
});

test("uiData declares the paths screens bind; only a list has item fields", () => {
  const check = (uiData: unknown) =>
    validateDocument<ExtensionManifest>("extension", manifest({uiData} as Partial<ExtensionManifest>), "Extensions/phone.pxextension");
  const valid = check({"ext.phone.unread": {type: "integer"}, "ext.phone.messages": {type: "list", fields: ["id", "body"]}});
  assert.equal(valid.valid, true, JSON.stringify(valid.diagnostics));
  const codes = (uiData: unknown) => check(uiData).diagnostics.map((item) => item.code);
  assert.ok(codes({"ext.phone.unread": {type: "integer", fields: ["x"]}}).includes("PXSDKSEM1145"));
  assert.ok(codes({"ext.phone.owner": {type: "object"}, "ext.phone.owner.name": {type: "string"}}).includes("PXSDKSEM1145"));
  assert.equal(check({"phone.unread": {type: "integer"}}).valid, false, "outside ext.");
  assert.equal(check({"ext.phone.unread": {type: "date"}}).valid, false, "unknown type");
  // A path's description in each editor language, like displayNames.
  const described = check({"ext.phone.unread": {type: "integer", description: "Unread messages",
    descriptions: {"zh-TW": "未讀訊息", "zh-CN": "未读消息", ja: "未読メッセージ", en: "Unread messages"}}});
  assert.equal(described.valid, true, JSON.stringify(described.diagnostics));
  assert.equal(check({"ext.phone.unread": {type: "integer", descriptions: {fr: "Non lus"}}}).valid, false, "only the editor languages");
  assert.equal(check({"ext.phone.unread": {type: "integer", descriptions: {ja: ""}}}).valid, false, "no empty text");
});

test("a data file's fields say what an editor shows, also in each editor language", () => {
  const file = {path: "Content/Phone/phone.json", default: {contacts: []}, schema: {type: "object", title: "Phone",
    properties: {contacts: {type: "array", title: "Contacts", labels: {"zh-TW": "聯絡人", "zh-CN": "联系人", ja: "連絡先", en: "Contacts"},
      items: {type: "object", properties: {id: {type: "string"}, name: {type: "string", description: "Shown in the list",
        descriptions: {ja: "一覧に表示される名前", en: "Shown in the list"}}}}}}}};
  assert.deepEqual(dataFieldTexts(file), [
    {pointer: "", title: "Phone"},
    {pointer: "/properties/contacts", title: "Contacts", labels: {"zh-TW": "聯絡人", "zh-CN": "联系人", ja: "連絡先", en: "Contacts"}},
    {pointer: "/properties/contacts/items/properties/name", description: "Shown in the list",
      descriptions: {ja: "一覧に表示される名前", en: "Shown in the list"}}]);
  assert.equal(validateDocument("extension", manifest({data: [file]} as never)).valid, true);
  const problems = (name: unknown) => validateDocument("extension", manifest({data: [{...file, schema: {type: "object",
    properties: {name}}}]} as never)).diagnostics.map((item) => `${item.code} ${item.details ?? ""}`);
  assert.deepEqual(problems({type: "string", labels: {fr: "Nom"}}), ["PXSDKSEM1149 /data/0/schema/properties/name/labels/fr"]);
  assert.deepEqual(problems({type: "string", descriptions: "Name"}), ["PXSDKSEM1149 /data/0/schema/properties/name/descriptions"]);
  assert.deepEqual(problems({type: "string", labels: {en: ""}, title: ""}),
    ["PXSDKSEM1149 /data/0/schema/properties/name/title", "PXSDKSEM1149 /data/0/schema/properties/name/labels/en"]);
});

test("extensionApiAcceptance says whether this engine runs an API line", () => {
  const newest = ENGINE_VERSION.split(".").slice(0, 2).map(Number).join(".");
  assert.deepEqual(extensionApiAcceptance("0.1"), {apiVersion: "0.1", status: "accepted", oldest: "0.1", newest,
    engineVersion: ENGINE_VERSION});
  assert.equal(extensionApiAcceptance("9.0").status, "tooNew");
  assert.equal(extensionApiAcceptance("0.0").status, "tooOld");
  assert.equal(extensionApiAcceptance("0.1.0").status, "invalid");
  assert.equal(extensionApiAcceptance(undefined).status, "unspecified");
  assert.equal(extensionApiAcceptance("0.2", "0.2.5").status, "accepted");
  assert.equal(extensionApiAcceptance("0.3", "0.2.5").newest, "0.2");
});

test("a data field chosen from another file's records is declared with optionsFrom and checked", () => {
  const contacts = {path: "Content/Phone/contacts.json", default: {contacts: [{id: "aoi", name: {en: "Aoi", ja: "葵"}}, {id: "ren", name: "Ren"}]},
    schema: {type: "object", properties: {contacts: {type: "array", items: {type: "object", properties: {id: {type: "string"},
      name: {}}}}, byId: {type: "object", additionalProperties: {type: "object", properties: {title: {type: "string"}}}}}}};
  const field = (optionsFrom: unknown, type = "string") => ({path: "Content/Phone/groups.json", default: {groups: []},
    schema: {type: "object", properties: {groups: {type: "array", items: {type: "object", properties: {
      members: {type: "array", items: {type, optionsFrom}}}}}}}});
  const check = (optionsFrom: unknown, type?: string) => dataOptionsProblems([contacts, field(optionsFrom, type)] as never)
    .map(([pointer, message]) => `${pointer.replace("/data/1/schema/properties/groups/items/properties/members/items", "~")} ${message}`);
  assert.deepEqual(check({data: contacts.path, pointer: "/contacts", key: "id", label: "name"}), []);
  assert.deepEqual(check({data: contacts.path, pointer: "/byId", label: "title"}), [], "records in an object: the key is the name");
  assert.deepEqual(check({data: contacts.path, pointer: "/contacts"}),
    ["~/optionsFrom optionsFrom needs key: the records at /contacts are a list (which property is stored?)"]);
  assert.deepEqual(check({data: contacts.path, pointer: "/contacts", key: "ID"}),
    ["~/optionsFrom/key The records at /contacts in Content/Phone/contacts.json have no ID (they have id, name)"]);
  assert.deepEqual(check({data: "Content/Other.json", pointer: "/contacts", key: "id"}),
    ["~/optionsFrom/data optionsFrom.data names Content/Other.json, which this extension's data does not declare"]);
  assert.deepEqual(check({data: contacts.path, pointer: "/people", key: "id"}),
    ["~/optionsFrom/pointer optionsFrom.pointer /people finds nothing in Content/Phone/contacts.json (its schema or default)"]);
  assert.deepEqual(check({data: contacts.path, pointer: "contacts", key: "id"}),
    ["~/optionsFrom/pointer optionsFrom.pointer must be a JSON pointer such as /contacts (\"\" is the whole file)"]);
  assert.deepEqual(check({data: contacts.path, pointer: "/contacts", key: "id"}, "object"),
    ["~/optionsFrom optionsFrom goes on a string or number field (on an array's items for several choices)"]);
  assert.deepEqual(check({data: contacts.path, pointer: "/contacts", key: "id", from: 1}),
    ["~/optionsFrom optionsFrom has no from: it takes data, pointer, key and label"]);
  // validate reports them (PXSDKSEM1148); the options an editor shows.
  const declared = manifest({data: [contacts, field({pointer: "/groups", key: "nope"})]} as never);
  assert.deepEqual(validateDocument("extension", declared).diagnostics.map((item) => item.code), ["PXSDKSEM1148"]);
  assert.deepEqual(dataFieldOptions({pointer: "/contacts", key: "id", label: "name"}, contacts.default),
    [{value: "aoi", label: {en: "Aoi", ja: "葵"}}, {value: "ren", label: "Ren"}]);
  assert.deepEqual(dataFieldOptions({pointer: "/byId", label: "title"}, {byId: {a: {title: "A"}, b: {}}}),
    [{value: "a", label: "A"}, {value: "b", label: "b"}]);
  assert.deepEqual(dataFieldOptions({pointer: "/missing", key: "id"}, {}), []);
});
