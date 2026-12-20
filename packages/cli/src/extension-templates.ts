// `prismatix extension create <id> --template <purpose>`: a starting point for
// each kind of extension, written so it plays as created (the native one
// once its library is built). Each one is TypeScript and uses only the
// public packages: `@prisx/prismatix-runtime` (and its /native entry) for the
// game side, `@prisx/prismatix-authoring-sdk` for screens.
//
//   command   a Story command that gives the Story a value back
//   screen    a screen of its own that asks the player; the answer goes to the Story
//   hud       an always-on HUD element in a slot (hud.corner), fed by UI data
//   effect    a Stage effect (.pxeffect and its HLSL shader)
//   text-tag  a text tag that moves each glyph ([<name>]...[/<name>])
//   native    a C library (layer 2) behind a named service, built with CMake
//
// Words a player sees and the labels Studio shows come in zh-TW, zh-CN, ja
// and en. PrismatiX Studio's New Extension dialog runs the same code.

import {readFile} from "node:fs/promises";
import {fileURLToPath} from "node:url";

import type {ExtensionCommand, ExtensionAction, GameExtensionManifest} from "@prisx/prismatix-authoring-sdk";

export const EXTENSION_TEMPLATES = ["command", "screen", "hud", "effect", "text-tag", "native"] as const;
export type ExtensionTemplate = typeof EXTENSION_TEMPLATES[number];

/** The desktop platforms a native template lists; CMake builds the one it runs on. */
export const NATIVE_TEMPLATE_PLATFORMS = ["win32-x64", "win32-arm64", "linux-x64", "linux-arm64", "darwin-x64", "darwin-arm64"] as const;

type Localized = {readonly "zh-TW": string; readonly "zh-CN": string; readonly ja: string; readonly en: string};

export interface TemplateParts {
  /** Fields that replace or join the game side of the manifest. */
  readonly manifest: Partial<GameExtensionManifest> & Pick<GameExtensionManifest, "commands" | "actions" | "capabilities">;
  /** The entry (main.ts). */
  readonly entry: string;
  /** Other files, by path relative to the extension's folder. */
  readonly files: readonly (readonly [string, string])[];
  /** How to try it, shown after create. */
  readonly notes: readonly string[];
}

/** `my-fx` -> `my-fx`; `My_FX.v2` -> `my-fx-v2`: the lowercase name routes, text tags and services use. */
export function extensionSlug(id: string): string {
  const slug = id.toLowerCase().replace(/[^a-z0-9]+/gu, "-").replace(/^-+|-+$/gu, "");
  return /^[a-z]/u.test(slug) ? slug : `x${slug}`;
}

function words(zhTW: string, zhCN: string, ja: string, en: string): Localized {
  return {"zh-TW": zhTW, "zh-CN": zhCN, ja, en};
}

function header(id: string, what: string, lines: readonly string[]): string[] {
  return [`// ${id}: ${what}`, "//", ...lines.map((line) => line === "" ? "//" : `// ${line}`)];
}

const sandbox = [
  "The build bundles this file into one module that runs in the game's sandboxed",
  "JavaScript host (QuickJS), in the Player and the Preview alike: no Node.js, DOM,",
  "Date or Math.random; ctx.random and ctx.time replace them, so saves, loads and",
  "rollback replay it exactly.",
];

function commandTemplate(id: string, namespace: string): TemplateParts {
  const command: ExtensionCommand = {
    id: `${namespace}.roll`, displayName: "Roll a die", labels: words("擲骰子", "掷骰子", "サイコロを振る", "Roll a die"),
    description: "Rolls a die with the given number of sides; the Story stores the number.",
    descriptions: words("擲一顆指定面數的骰子，點數交給劇本。", "掷一颗指定面数的骰子，点数交给剧本。",
      "指定した面数のサイコロを振り、出目をストーリーに渡します。", "Rolls a die with the given number of sides; the Story stores the number."),
    await: false, rollback: "reversible", result: "integer", capabilities: ["runtime"],
    parameters: [{name: "sides", type: "integer", default: 6, range: {minimum: 2, maximum: 100},
      displayName: "Sides", labels: words("面數", "面数", "面の数", "Sides")}],
  };
  return {
    manifest: {capabilities: ["runtime"], commands: [command], actions: []},
    entry: [
      ...header(id, "a Story command that gives the Story a value back.", [
        `[${command.id} sides=6 -> rolled] rolls a die and stores the number in the`,
        "Story variable rolled (declare it first: [var rolled=0]). The manifest's",
        "\"result\": \"integer\" is the type the variable must have; what the handler",
        "returns is the value.", "", ...sandbox]),
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "",
      "const ctx = createPrismatiXContext();",
      "",
      `defineCommand(${JSON.stringify(command.id)}, ({sides}) => {`,
      "  // ctx.random belongs to this extension and is saved with the game: after a",
      "  // load or rollback the same roll comes back.",
      "  const value = ctx.random.int(1, sides ?? 6);",
      `  ctx.log.info(${JSON.stringify(command.id)}, sides, "->", value);`,
      "  return value;",
      "});",
      "",
    ].join("\n"),
    files: [],
    notes: [`Try it: [var rolled=0] then [${command.id} sides=6 -> rolled] in a Story.`],
  };
}

function screenTemplate(id: string, namespace: string): TemplateParts {
  const route = `${extensionSlug(id)}.ask`;
  const ask: ExtensionCommand = {
    id: `${namespace}.ask`, displayName: "Ask on a screen", labels: words("在畫面上詢問", "在画面上询问", "画面で聞く", "Ask on a screen"),
    description: "The Story's next choice is asked on the extension's own screen instead of the choice bar.",
    descriptions: words("劇本的下一個選項改在擴充自己的畫面上詢問，而不是選項列。", "剧本的下一个选项改在扩展自己的画面上询问，而不是选项栏。",
      "ストーリーの次の選択肢を、選択肢バーではなく拡張機能の画面で聞きます。",
      "The Story's next choice is asked on the extension's own screen instead of the choice bar."),
    await: false, rollback: "reversible", capabilities: ["runtime", "ui"], parameters: [],
  };
  const key = (name: string) => `ext.${namespace}.${name}`;
  return {
    manifest: {
      capabilities: ["runtime", "ui", "persistence"], commands: [ask], actions: [],
      ui: {routes: {[route]: "ui/Ask.tsx"}},
      uiData: {[key("options")]: {type: "list", fields: ["key", "text", "enabled"],
        description: "The choice's options: key its index in the choice, enabled false for one greyed out"}},
      strings: {[key("question")]: words("要走哪條路？", "要走哪条路？", "どの道を行く？", "Which way?")},
    },
    entry: [
      ...header(id, "a screen of its own that asks the Story's next choice.", [
        `[${ask.id}] before a [choice] shows that choice on ui/Ask.tsx (route ${route})`,
        "instead of the choice bar. Each option there is a button that picks it",
        "(choice.select), so what happens next is the Story's: the option's own",
        "lines, its label, a [set] under it. The Story keeps the choice, so a save,",
        "a load and a rollback come back to the open screen. The words are the",
        "manifest's \"strings\", in the player's language; the options are the",
        "Story's, in its language.", "", ...sandbox]),
      "import {createPrismatiXContext, defineCommand, type ChoiceModel} from \"@prisx/prismatix-runtime\";",
      "",
      "const ctx = createPrismatiXContext();",
      `const route = ${JSON.stringify(route)};`,
      "// Saved with the game: the next choice goes on the screen.",
      "const armed = ctx.state.define<boolean>(\"ask.armed\", {initial: false, version: 1});",
      "let shown = false;",
      "",
      "function update(choices: readonly ChoiceModel[]): void {",
      "  if (!armed.get()) return;",
      "  if (choices.length === 0) {",
      "    // The choice was answered (or rolled back): the screen goes with it.",
      "    if (shown) ctx.ui.closeModal(route);",
      "    shown = false;",
      "    armed.set(false);",
      "    return;",
      "  }",
      `  ctx.ui.setData(${JSON.stringify(key("options"))}, choices.map((choice) =>`,
      "    ({key: choice.index, text: choice.text, enabled: !choice.disabled})));",
      "  if (!shown) shown = ctx.ui.showModal(route);",
      "}",
      "",
      `defineCommand(${JSON.stringify(ask.id)}, () => {`,
      "  armed.set(true);",
      "  shown = false;",
      "  // The choice comes on a later line; a choice already up goes on the screen now.",
      "  const choices = ctx.session.choices();",
      "  if (choices.length > 0) update(choices);",
      "});",
      "",
      "ctx.session.observeChoices(update);",
      "",
    ].join("\n"),
    files: [["ui/Ask.tsx", [
      `// ${id}: the screen ${ask.id} shows a choice on. Its options are the Story's,`,
      `// published by main.ts as ${key("options")}; each button picks one (choice.select).`,
      "// textKey shows the extension's own strings in the player's language.",
      "import {Button, Group, ItemsList, Scene, Text, actions} from \"@prisx/prismatix-authoring-sdk\";",
      "",
      "export default (",
      "  <Scene name=\"Ask\" width={1280} height={720}>",
      "    <Group name=\"AskShade\" fill style={{background: \"#000000B3\"}} accessibilityRole=\"dialog\">",
      "      <Group name=\"AskBox\" position={[340, 170]} size={[600, 380]} style={{background: \"#14161CF2\", radius: 8}}>",
      `        <Text name="AskQuestion" position={[0, 30]} size={[600, 50]} fontSize={30} horizontalAlignment="Center"`,
      `          minFontSize={20} textOverflow="ellipsis" maxLines={1} text="Which way?" textKey="${key("question")}" />`,
      "        <ItemsList name=\"AskOptions\" position={[50, 110]} size={[500, 250]} itemExtent={[500, 56]} gap={[0, 12]}",
      `          items={{path: "${key("options")}", key: "key"}}>`,
      "          <Group name=\"AskOptionTemplate\" size={[500, 56]}>",
      "            <Button name=\"AskOption\" fill fontSize={24} minFontSize={16} textOverflow=\"ellipsis\" maxLines={2}",
      "              bind={{text: \"item.text\", enabled: \"item.enabled\"}} action={actions.choice.select(\"$key\")}",
      "              focusMode=\"All\" style={{disabledOpacity: 0.45}} />",
      "          </Group>",
      "        </ItemsList>",
      "      </Group>",
      "    </Group>",
      "  </Scene>",
      ");",
      "",
    ].join("\n")]],
    notes: [`Try it: [${ask.id}] on the line before a [choice] in a Story.`],
  };
}

function hudTemplate(id: string, namespace: string): TemplateParts {
  const add: ExtensionCommand = {
    id: `${namespace}.add`, displayName: "Add", labels: words("加分", "加分", "加点", "Add points"),
    description: "Adds to the count the HUD shows; saved and rolled back with the game.",
    descriptions: words("增加 HUD 顯示的數字；隨存檔保存、隨回溯還原。", "增加 HUD 显示的数字；随存档保存、随回溯还原。",
      "HUD の数を増やします。セーブと巻き戻しに従います。", "Adds to the count the HUD shows; saved and rolled back with the game."),
    await: false, rollback: "reversible", capabilities: ["runtime", "ui", "persistence"],
    parameters: [{name: "amount", type: "integer", default: 1, displayName: "Amount", labels: words("數量", "数量", "量", "Amount")}],
  };
  const count = `ext.${namespace}.count`;
  const label = `ext.${namespace}.label`;
  return {
    manifest: {
      capabilities: ["runtime", "ui", "persistence"], commands: [add], actions: [],
      slots: [{slot: "hud.corner", screen: "ui/Badge.tsx"}],
      strings: {[label]: words("分數", "分数", "スコア", "Score")},
      uiData: {[count]: {type: "integer", description: "The count the HUD badge shows."}},
    },
    entry: [
      ...header(id, "an always-on HUD element in a slot.", [
        "ui/Badge.tsx goes into the stock HUD's hud.corner slot (a game with a HUD of",
        "its own gets it where that screen names slot:corner). It binds UI data this",
        `file publishes: ${count}, declared in the manifest's "uiData" so validate`,
        `checks the binding. [${add.id} amount=1] adds to it. The count is kept with`,
        "ctx.state, so saves, loads and rollback bring it back; state.restored and",
        "engine.ready publish it again.", "", ...sandbox]),
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "",
      "const ctx = createPrismatiXContext();",
      "const state = ctx.state.define<number>(\"count\", {initial: 0});",
      "",
      "function publish(): void {",
      `  ctx.ui.setData(${JSON.stringify(count)}, state.get());`,
      "}",
      "",
      `defineCommand(${JSON.stringify(add.id)}, ({amount}) => {`,
      "  state.update((value) => value + (amount ?? 1));",
      "  publish();",
      "});",
      "",
      "ctx.events.on(\"engine.ready\", publish);",
      "ctx.events.on(\"state.restored\", publish);",
      "publish();",
      "",
    ].join("\n"),
    files: [["ui/Badge.tsx", [
      `// ${id}: the HUD badge (slot hud.corner). The label is the extension's own`,
      `// string; the number is ${count}, which main.ts publishes.`,
      "import {Group, Scene, Text} from \"@prisx/prismatix-authoring-sdk\";",
      "",
      "export default (",
      "  <Scene name=\"Badge\" width={1280} height={720}>",
      "    {/* The root's children go into the slot, so the box is one of them. */}",
      "    <Group name=\"BadgeRoot\" fill>",
      "      <Group name=\"BadgeBox\" size={[150, 40]} style={{background: \"#000000A6\", radius: 6}}>",
      `        <Text name="BadgeLabel" position={[12, 8]} size={[80, 24]} fontSize={18} text="Score" textKey="${label}" />`,
      `        <Text name="BadgeCount" position={[92, 8]} size={[46, 24]} fontSize={18} horizontalAlignment="Right"`,
      `          template="{${count}}" />`,
      "      </Group>",
      "    </Group>",
      "  </Scene>",
      ");",
      "",
    ].join("\n")]],
    notes: [`Try it: [${add.id} amount=1] in a Story; the badge sits in the HUD's corner.`],
  };
}

function effectTemplate(id: string, namespace: string): TemplateParts {
  const effect = `${extensionSlug(id)}-sepia`;
  const command: ExtensionCommand = {
    id: `${namespace}.sepia`, displayName: "Sepia", labels: words("懷舊色調", "怀旧色调", "セピア", "Sepia"),
    description: "Turns the Stage sepia over the given seconds (amount 0 takes it away).",
    descriptions: words("在指定秒數內讓舞台轉為懷舊色調（amount 0 取消）。", "在指定秒数内让舞台转为怀旧色调（amount 0 取消）。",
      "指定秒数でステージをセピアにします（amount 0 で解除）。", "Turns the Stage sepia over the given seconds (amount 0 takes it away)."),
    await: false, rollback: "reversible", capabilities: ["runtime"],
    parameters: [
      {name: "amount", type: "number", default: 1, range: {minimum: 0, maximum: 1}, displayName: "Amount",
        labels: words("強度", "强度", "強さ", "Amount")},
      {name: "seconds", type: "number", default: 1, range: {minimum: 0, maximum: 10}, displayName: "Seconds",
        labels: words("秒數", "秒数", "秒数", "Seconds")},
    ],
  };
  return {
    manifest: {
      capabilities: ["runtime"], commands: [command], actions: [],
      effects: [{id: effect, source: `effects/${effect}.pxeffect`}],
    },
    entry: [
      ...header(id, "a Stage effect.", [
        `effects/${effect}.pxeffect names the HLSL shader beside it; the Packager`,
        "compiles it for every graphics backend when the game is built. A Story",
        `plays it directly, [effect ${effect} 1s amount=0.8] and [effect none], or`,
        `through [${command.id} amount=0.8 seconds=1] below. Custom effects need the`,
        "project's \"graphicsTier\": \"gpu-effects\"; the Web Players and the WASM",
        "Preview have no custom-effect backend.", "", ...sandbox]),
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "",
      "const ctx = createPrismatiXContext();",
      "",
      `defineCommand(${JSON.stringify(command.id)}, ({amount, seconds}) => {`,
      "  // The Stage effect's state is saved and rolled back with the game.",
      "  if ((amount ?? 1) <= 0) ctx.stage.clearCustomEffect();",
      `  else ctx.stage.customEffect(${JSON.stringify(effect)}, seconds ?? 1, {amount: amount ?? 1});`,
      "});",
      "",
    ].join("\n"),
    files: [
      [`effects/${effect}.pxeffect`, `${JSON.stringify({format: "PrismatiXEffect", schemaRevision: 1, id: effect,
        targetLayer: "stage", shader: `${effect}.frag.hlsl`,
        uniforms: [{name: "amount", type: "number", slot: 0, default: 1, minimum: 0, maximum: 1}]}, null, 2)}\n`],
      [`effects/${effect}.frag.hlsl`, [
        `// ${effect}: the Stage in sepia, faded in by progress, as strong as "amount".`,
        "// The interface is fixed (docs/ui-reference.md, Custom render effects): the",
        "// Stage at t0/s0, the declared uniforms in parameters[slot].",
        "cbuffer PrismatiXEffectContext : register(b0, space3) {",
        "  float2 texelSize;",
        "  float progress;",
        "  float randomSeed;",
        "  float4 parameters[8];",
        "  float4 viewport; // logical x, y, width, height",
        "};",
        "Texture2D stageTexture : register(t0, space2);",
        "SamplerState stageSampler : register(s0, space2);",
        "struct Input { float4 color : COLOR0; float2 uv : TEXCOORD0; };",
        "float4 main(Input input) : SV_Target {",
        "  float4 color = stageTexture.Sample(stageSampler, input.uv) * input.color;",
        "  float grey = dot(color.rgb, float3(0.299, 0.587, 0.114));",
        "  float3 sepia = grey * float3(1.07, 0.74, 0.43);",
        "  return float4(lerp(color.rgb, sepia, saturate(parameters[0].x * progress)), color.a);",
        "}",
        "",
      ].join("\n")],
    ],
    notes: [`Try it: [effect ${effect} 1s amount=0.8] in a Story.`],
  };
}

function textTagTemplate(id: string, _namespace: string): TemplateParts {
  const name = `${extensionSlug(id).slice(0, 28).replace(/-+$/u, "")}-hop`;
  return {
    manifest: {
      capabilities: ["runtime"], commands: [], actions: [],
      textTags: [{name, displayName: "Hop",
        description: "Each glyph hops in turn. height: pixels; speed: hops a second.",
        parameters: [{name: "height", default: 6, range: {minimum: 0, maximum: 40}},
          {name: "speed", default: 2, range: {minimum: 0, maximum: 10}}],
        y: "-height * max(0, sin(2 * pi * speed * t - i * 0.6))"}],
    },
    entry: [
      ...header(id, "a text tag.", [
        `The manifest's "textTags" declares [${name}]...[/${name}]: each glyph of the run`,
        "hops in turn. x, y and alpha are expressions of i (the glyph's index in the",
        "run), n (the run's glyph count), t (seconds since the text appeared), pi and",
        "the tag's parameters, evaluated by the Player for every glyph, so the tag",
        "needs no code here; the Web Players draw it too. A line may set them:",
        `[${name} height=10 speed=3]...[/${name}].`, "", ...sandbox]),
      "export {};",
      "",
    ].join("\n"),
    files: [],
    notes: [`Try it: a line such as 「[${name}]hop![/${name}]」 in a Story.`],
  };
}

function nativeBase(id: string): string {
  return extensionSlug(id).replace(/-/gu, "_");
}

/** Where the manifest expects each platform's library, relative to the extension folder. */
export function nativeTemplateLibrary(id: string, platform: string): string {
  const base = nativeBase(id);
  const file = platform.startsWith("win32") ? `${base}.dll` : platform.startsWith("darwin") ? `lib${base}.dylib` : `lib${base}.so`;
  return `native/${platform}/${file}`;
}

async function nativeTemplate(id: string, namespace: string): Promise<TemplateParts> {
  const base = nativeBase(id);
  const service = `${extensionSlug(id)}.greet`;
  const hello: ExtensionCommand = {
    id: `${namespace}.hello`, displayName: "Hello", labels: words("原生問候", "原生问候", "ネイティブのあいさつ", "Native hello"),
    description: "Asks the native library to greet a name; the Story stores the greeting.",
    descriptions: words("請原生程式庫向名字問候，問候語交給劇本。", "请原生程序库向名字问候，问候语交给剧本。",
      "ネイティブライブラリに名前へのあいさつを頼み、ストーリーに渡します。",
      "Asks the native library to greet a name; the Story stores the greeting."),
    await: false, rollback: "reversible", result: "string", capabilities: ["runtime", "native"],
    parameters: [{name: "name", type: "string", default: "PrismatiX", displayName: "Name", labels: words("名字", "名字", "名前", "Name")}],
  };
  const abi = await readFile(fileURLToPath(new URL("../../templates/extension/native/PxPluginAbi.h", import.meta.url)), "utf8");
  const platformCases = [
    "if(WIN32)",
    "  if(CMAKE_C_COMPILER_ARCHITECTURE_ID MATCHES \"ARM64\" OR CMAKE_SYSTEM_PROCESSOR MATCHES \"^(ARM64|arm64|aarch64)$\")",
    "    set(PX_PLATFORM win32-arm64)",
    "  else()",
    "    set(PX_PLATFORM win32-x64)",
    "  endif()",
    "elseif(APPLE)",
    "  set(PX_ARCH \"${CMAKE_OSX_ARCHITECTURES}\")",
    "  if(PX_ARCH STREQUAL \"\")",
    "    set(PX_ARCH \"${CMAKE_SYSTEM_PROCESSOR}\")",
    "  endif()",
    "  if(PX_ARCH MATCHES \";\")",
    "    message(FATAL_ERROR \"Build one architecture at a time (CMAKE_OSX_ARCHITECTURES=arm64 or x86_64)\")",
    "  elseif(PX_ARCH MATCHES \"^(arm64|aarch64)$\")",
    "    set(PX_PLATFORM darwin-arm64)",
    "  else()",
    "    set(PX_PLATFORM darwin-x64)",
    "  endif()",
    "elseif(ANDROID)",
    "  set(PX_PLATFORM android-arm64)",
    "elseif(CMAKE_SYSTEM_PROCESSOR MATCHES \"^(aarch64|arm64|ARM64)$\")",
    "  set(PX_PLATFORM linux-arm64)",
    "else()",
    "  set(PX_PLATFORM linux-x64)",
    "endif()",
  ];
  return {
    manifest: {
      capabilities: ["runtime", "native"], commands: [hello], actions: [],
      platforms: [...NATIVE_TEMPLATE_PLATFORMS],
      native: {abi: 1, services: [service],
        libraries: Object.fromEntries(NATIVE_TEMPLATE_PLATFORMS.map((platform) => [platform, {path: nativeTemplateLibrary(id, platform)}]))},
    } as TemplateParts["manifest"],
    entry: [
      ...header(id, "a native library (layer 2) behind a named service.", [
        `src/${base}.c registers the service ${service}; CMakeLists.txt builds it into`,
        "native/<platform>/, where the manifest's \"native\" looks:",
        "",
        "  cmake -S . -B .build -DCMAKE_BUILD_TYPE=Release",
        "  cmake --build .build --config Release",
        "",
        `[${hello.id} name="Aoi" -> greeting] asks it for a greeting (declare greeting`,
        "first: [var greeting=\"\"]). The request is journaled: a load or rollback",
        "replays the answer instead of calling the library again. Local builds sign",
        "the library with a development key; `prismatix extension pack` signs it with",
        "yours (--signing-key). Native libraries run on desktop and Android Players,",
        "not on the Web, and not in the Preview (prismatix dev, Studio): there the",
        "service is missing and the command says so.", "", ...sandbox]),
      "import {createPrismatiXContext, defineCommand} from \"@prisx/prismatix-runtime\";",
      "import {createPrismatiXNative} from \"@prisx/prismatix-runtime/native\";",
      "",
      "const ctx = createPrismatiXContext();",
      "const native = createPrismatiXNative();",
      "",
      `defineCommand(${JSON.stringify(hello.id)}, ({name}) => {`,
      `  if (!native.has(${JSON.stringify(service)})) {`,
      `    ctx.log.warn(${JSON.stringify(`${service} is not loaded here (the Preview, the Web, or the library is not built)`)});`,
      "    return \"\";",
      "  }",
      `  return native.requestText(${JSON.stringify(service)}, name ?? "PrismatiX");`,
      "});",
      "",
    ].join("\n"),
    files: [
      ["PxPluginAbi.h", abi],
      [`src/${base}.c`, [
        `/* ${id}: the native side. px_plugin_init registers ${service}, whose handler`,
        " * answers a name with a greeting. Handlers run on the game thread; a request",
        " * and its response are at most 16 MiB. The ABI (PxPluginAbi.h) is plain C and",
        " * versioned: docs/native-extensions.md, The C ABI. */",
        "#define PX_PLUGIN_BUILD 1",
        "#include \"PxPluginAbi.h\"",
        "",
        "#include <stdlib.h>",
        "#include <string.h>",
        "",
        "static const PxHostApi* g_host = NULL;",
        "",
        "static PxStatus Greet(void* user_data, const uint8_t* request, size_t size, PxResponse* response) {",
        "    static const char prefix[] = \"Hello from C, \";",
        "    (void)user_data;",
        "    char* text = (char*)malloc(sizeof prefix + size + 1);",
        "    if (!text) {",
        "        g_host->respond_error(response, \"out of memory\");",
        "        return PX_OK;",
        "    }",
        "    memcpy(text, prefix, sizeof prefix - 1);",
        "    if (size > 0) memcpy(text + sizeof prefix - 1, request, size);",
        "    text[sizeof prefix - 1 + size] = '!';",
        "    const PxStatus status = g_host->respond(response, (const uint8_t*)text, sizeof prefix + size);",
        "    free(text);",
        "    return status;",
        "}",
        "",
        "PX_PLUGIN_EXPORT uint32_t px_plugin_abi_version(void) { return PX_PLUGIN_ABI_VERSION; }",
        "",
        "PX_PLUGIN_EXPORT PxStatus px_plugin_init(const PxHostApi* host) {",
        "    if (!host || host->abi_version >> 16 != PX_PLUGIN_ABI_MAJOR || host->struct_size < sizeof(PxHostApi))",
        "        return PX_ERROR_ABI;",
        "    g_host = host;",
        `    host->log(host->host, PX_LOG_INFO, "${id}: loaded");`,
        `    return host->register_service(host->host, "${service}", &Greet, NULL);`,
        "}",
        "",
        "PX_PLUGIN_EXPORT void px_plugin_shutdown(void) { g_host = NULL; }",
        "",
      ].join("\n")],
      ["CMakeLists.txt", [
        `# ${id}: builds the native library for the computer it runs on into`,
        "# native/<platform>/, the path the manifest's \"native\" names:",
        "#   cmake -S . -B .build -DCMAKE_BUILD_TYPE=Release",
        "#   cmake --build .build --config Release",
        "# Windows (MSVC), Linux (GCC or Clang) and macOS (Apple Clang); for another",
        "# CPU build on that CPU or cross-compile with a toolchain file.",
        "cmake_minimum_required(VERSION 3.20)",
        `project(${base} LANGUAGES C)`,
        "",
        ...platformCases,
        "set(PX_OUTPUT \"${CMAKE_CURRENT_SOURCE_DIR}/native/${PX_PLATFORM}\")",
        "",
        `add_library(${base} SHARED src/${base}.c)`,
        `target_include_directories(${base} PRIVATE "\${CMAKE_CURRENT_SOURCE_DIR}")`,
        `set_target_properties(${base} PROPERTIES`,
        "  C_STANDARD 11",
        "  C_VISIBILITY_PRESET hidden",
        "  # The library alone goes into native/<platform>/; the $<0:> keeps",
        "  # multi-config generators from adding a Release/ folder.",
        "  RUNTIME_OUTPUT_DIRECTORY \"${PX_OUTPUT}$<0:>\"",
        "  LIBRARY_OUTPUT_DIRECTORY \"${PX_OUTPUT}$<0:>\"",
        "  ARCHIVE_OUTPUT_DIRECTORY \"${CMAKE_CURRENT_BINARY_DIR}$<0:>\"",
        "  PDB_OUTPUT_DIRECTORY \"${CMAKE_CURRENT_BINARY_DIR}$<0:>\")",
        "if(WIN32)",
        `  set_target_properties(${base} PROPERTIES PREFIX "")`,
        "endif()",
        `message(STATUS "${id}: \${PX_PLATFORM} -> \${PX_OUTPUT}")`,
        "",
      ].join("\n")],
    ],
    notes: [
      `Build the library first: cmake -S <folder> -B <folder>/.build -DCMAKE_BUILD_TYPE=Release && cmake --build <folder>/.build --config Release`,
      `Then try it: [var greeting=""] and [${hello.id} name="Aoi" -> greeting] in a Story (prismatix run; the Preview does not load native libraries).`,
    ],
  };
}

/** The files and manifest fields of one purpose template. */
export async function extensionTemplate(template: ExtensionTemplate, id: string, namespace: string): Promise<TemplateParts> {
  switch (template) {
    case "command": return commandTemplate(id, namespace);
    case "screen": return screenTemplate(id, namespace);
    case "hud": return hudTemplate(id, namespace);
    case "effect": return effectTemplate(id, namespace);
    case "text-tag": return textTagTemplate(id, namespace);
    case "native": return nativeTemplate(id, namespace);
  }
}
