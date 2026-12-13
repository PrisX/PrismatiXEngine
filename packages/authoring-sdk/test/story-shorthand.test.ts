import assert from "node:assert/strict";
import test from "node:test";

import {applyStoryIdentityMap, compileProject, compileStory, createStoryAssetIndex, externalizeStoryIds,
  normalizeProject, parseStory, synchronizeStoryIdentityMap} from "../src/index.js";
import type {CharacterDocument} from "../src/index.js";

const yuki: CharacterDocument = {
  format: "PrismatiXCharacter",
  schemaRevision: 1,
  id: "11111111-1111-4111-8111-111111111111",
  displayName: "雪",
  aliases: ["yuki"],
  defaultExpressionId: "22222222-2222-4222-8222-222222222222",
  expressions: [
    {id:"22222222-2222-4222-8222-222222222222",name:"Smile",aliases:["smile"],assetId:"33333333-3333-4333-8333-333333333333"},
    {id:"44444444-4444-4444-8444-444444444444",name:"Angry",aliases:["angry"],assetId:"55555555-5555-4555-8555-555555555555"},
  ],
};

const assets = createStoryAssetIndex({
  bg: ["Assets/bg", "Assets/cg"],
  rule: ["Assets/rule"],
  voice: ["Assets/voice"],
  bgm: ["Assets/bgm"],
}, [
  "Assets/bg/school.png", "Assets/cg/ev01.png", "Assets/cg/school.png",
  "Assets/rule/wipe.png", "Assets/voice/yuki/y001.ogg",
  "Assets/voice/kei/k001.ogg", "Assets/voice/kei/dup.ogg", "Assets/voice/yuki/dup.ogg",
  "Assets/bgm/theme.ogg", "Assets/bgm/theme.wav",
]);

function operations(source: string, context: Partial<Parameters<typeof compileStory>[1]> = {}) {
  const result = compileStory(parseStory(source, "Story/short.pxstory"),
    {documentId: "short", ...context});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations;
}

/**
 * The operations of `source` with its save identities in a sidecar (its [id]
 * lines moved there), after `edit` changed the Story and the sidecar was synced.
 */
function sidecarOperations(source: string, edit: (text: string) => string = (text) => text,
  context: Partial<Parameters<typeof compileStory>[1]> = {}) {
  const path = "Story/short.pxstory";
  const moved = externalizeStoryIds(source, {path});
  assert.equal(moved.valid, true, JSON.stringify(moved.diagnostics));
  const edited = edit(moved.source!);
  const synced = synchronizeStoryIdentityMap(edited, moved.map, {path});
  assert.equal(synced.valid, true, JSON.stringify(synced.diagnostics));
  const result = compileStory(applyStoryIdentityMap(parseStory(edited, path), synced.map!),
    {documentId: "short", ...context});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return result.runtimeIr!.operations;
}

function codes(source: string, context: Partial<Parameters<typeof compileStory>[1]> = {}) {
  const document = parseStory(source, "Story/short.pxstory");
  return [...document.diagnostics,
    ...compileStory(document, {documentId: "short", ...context}).diagnostics]
    .map((item) => item.code);
}

test("inline speaker lines speak once and return to narration", () => {
  const ops = operations("@yuki おはよう。\n@直哉「うっぷ……」\n@\"Old Man\" (coughs) Hello.\n風が吹く。\n",
    {characters: [yuki]});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.speaker ?? "", args.character ?? "", args.text]), [
    ["dialogue", "雪", yuki.id, "おはよう。"],
    ["dialogue", "直哉", "", "「うっぷ……」"],
    ["dialogue", "Old Man", "", "(coughs) Hello."],
    ["narration", "", "", "風が吹く。"],
  ]);
});

test("display-name speaker blocks need no quotes or character catalog", () => {
  const ops = operations("@直哉\n「一行目」\n「二行目」\n\n地の文。\n", {characters: [yuki]});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.speaker ?? ""]), [
    ["dialogue", "直哉"], ["dialogue", "直哉"], ["narration", ""],
  ]);
  assert.ok(codes("@yuko おはよう。\n", {characters: [yuki]}).includes("PXSTORY1102"));
});

test("trailing backslash keeps one advance across several source lines", () => {
  const document = parseStory("あれめんどくさいんだよなぁ。\\\n  他で返せたら、そっちでチャラにしたいものだ。\n@直哉「一行目\\\n二行目」\n末尾\\\\\n",
    "Story/multiline.pxstory");
  assert.deepEqual(document.diagnostics, []);
  const [first, second, third] = document.nodes;
  assert.equal(first?.text, "あれめんどくさいんだよなぁ。\n他で返せたら、そっちでチャラにしたいものだ。");
  assert.equal(first?.span.start.line, 1);
  assert.equal(first?.span.end.line, 2);
  assert.equal(second?.kind, "dialogue");
  assert.equal(second?.text, "「一行目\n二行目」");
  assert.equal(third?.text, "末尾\\\\", "an escaped backslash does not continue");
});

test("speaker options change expression and position before the line", () => {
  const ops = operations("[show yuki smile center]\n@yuki[angry left] もう！\n", {characters: [yuki]});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.expression ?? "", args.position ?? ""]), [
    ["showCharacter", "22222222-2222-4222-8222-222222222222", "2"],
    ["showCharacter", "44444444-4444-4444-8444-444444444444", "1"],
    ["dialogue", "", ""],
  ]);
  // Runtime IR requires one source id per operation.
  assert.equal(ops[1]!.sourceId, `${ops[2]!.sourceId}/showCharacter`);
  assert.equal(new Set(ops.map(({sourceId}) => sourceId)).size, ops.length);
  assert.ok(codes("@yuki[frown] hi\n", {characters: [yuki]}).includes("PXSTORY1114"));
  assert.ok(codes("@直哉[smile] hi\n").includes("PXSTORY1162"));
  assert.ok(codes("@yuki[smile]\nhi\n", {characters: [yuki]}).includes("PXSTORY1018"));
  assert.ok(codes("@yuki[mood=smile] hi\n", {characters: [yuki]}).includes("PXSTORY1017"));
});

test("a sidecar id pins every operation from one inline line", () => {
  const ops = sidecarOperations("[id greet]\n@yuki[smile] やあ\n", undefined, {characters: [yuki]});
  assert.equal(ops.length, 2);
  assert.equal(ops[0]!.sourceId, `${ops[1]!.sourceId}/showCharacter`);
  assert.equal(ops[1]!.sourceId, sidecarOperations("[id greet]\n@yuki[smile] やあ\n",
    (text) => text.replace("やあ", "違う文"), {characters: [yuki]})[1]!.sourceId);
});

test("show classifies extra positional words as expression or position", () => {
  const [shown] = operations("[show yuki left smile]\n", {characters: [yuki]});
  assert.equal(shown?.arguments.expression, "22222222-2222-4222-8222-222222222222");
  assert.equal(shown?.arguments.position, "1");
  assert.ok(codes("[show yuki smile angry]\n", {characters: [yuki]}).includes("PXSTORY1016"));
});

test("storyAssets roots resolve short names with explicit precedence", () => {
  const result = compileStory(parseStory(
    "[bg school transition=wipe rule=wipe]\n[bg ev01]\n@yuki[voice=y001] hi\n@kei[voice=kei/dup] yo\n[bgm theme.ogg]\n[bg Assets/cg/school.png]\n"),
  {documentId: "assets", storyAssets: assets});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const ops = result.runtimeIr!.operations;
  assert.deepEqual(ops.map(({arguments: args}) => args.asset ?? args.voice), [
    "Assets/bg/school.png", "Assets/cg/ev01.png", "Assets/voice/yuki/y001.ogg",
    "Assets/voice/kei/dup.ogg", "Assets/bgm/theme.ogg", "Assets/cg/school.png",
  ]);
  assert.equal(ops[0]!.arguments.rule, "Assets/rule/wipe.png");
  assert.ok(result.resourceDependencies?.includes("Assets/voice/yuki/y001.ogg"));
});

test("storyAssets reports ambiguous and missing short names at the argument", () => {
  const ambiguous = compileStory(parseStory("[bgm theme]\n@kei[voice=dup] yo\n"),
    {documentId: "assets", storyAssets: assets});
  assert.deepEqual(ambiguous.diagnostics.map(({code}) => code), ["PXSTORY1161", "PXSTORY1161"]);
  assert.equal(ambiguous.diagnostics[1]?.span?.start.column, 12);
  const missing = compileStory(parseStory("[bg shcool]\n"),
    {documentId: "assets", storyAssets: assets});
  assert.deepEqual(missing.diagnostics.map(({code}) => code), ["PXSTORY1160"]);
  assert.match(missing.diagnostics[0]!.message, /Assets\/bg, Assets\/cg/u);
});

test("storyAssets is an author-only manifest field", () => {
  const normalized = normalizeProject({project: {name: "Roots", storyAssets: {bg: ["Assets/bg"]}},
    sourceFiles: {"Story/main.pxstory": "[bg school]\n"}});
  assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
  assert.deepEqual(normalized.value?.storyAssets, {bg: ["Assets/bg"]});
  assert.equal("storyAssets" in (normalized.value?.project ?? {}), false);
  for (const storyAssets of [{background: ["Assets"]}, {bg: []}, {bg: ["../x"]}, ["Assets"]]) {
    const invalid = normalizeProject({project: {name: "Roots", storyAssets}});
    assert.deepEqual(invalid.diagnostics.map(({code}) => code), ["PXBUILD1056"]);
  }
});

test("distribution is an author-only manifest field", () => {
  const distribution = {executableName: "hikari", icon: "Assets/Branding/hikari.ico"};
  const normalized = normalizeProject({project: {name: "Brand", distribution},
    sourceFiles: {"Story/main.pxstory": "こんにちは。\n"}});
  assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
  assert.deepEqual(normalized.value?.distribution, distribution);
  assert.equal("distribution" in (normalized.value?.project ?? {}), false);
  for (const invalid of [{executableName: "a/b"}, {executableName: "game.exe"},
    {executableName: "CON"}, {executableName: " x"}, {icon: "../icon.ico"},
    {icon: "Assets/icon.jpg"}, {title: "x"}, "hikari"]) {
    const result = normalizeProject({project: {name: "Brand", distribution: invalid}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
});

test("distribution carries version information, a PNG icon, the layout and the macOS identity", () => {
  const distribution = {executableName: "Hikari", icon: "Assets/Branding/icon.png",
    productName: "光之軌跡", companyName: "Hikari Works", copyright: "© 2026 Hikari Works",
    version: "1.2.0-rc.1", layout: "bundled", engineFolder: "Data",
    macos: {bundleIdentifier: "jp.hikari-works.game"}};
  const normalized = normalizeProject({project: {name: "Brand", distribution},
    sourceFiles: {"Story/main.pxstory": "こんにちは。\n"}});
  assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
  assert.deepEqual(normalized.value?.distribution, distribution);
  for (const invalid of [{productName: ""}, {companyName: "two\nlines"}, {copyright: "x".repeat(257)},
    {version: 1}, {layout: "tidy"}, {engineFolder: "My Engine"}, {engineFolder: "../Engine"},
    {engineFolder: "Package"}, {engineFolder: "save.data"}, {engineFolder: ".hidden"},
    {macos: {bundleIdentifier: "game"}}, {macos: {bundleIdentifier: "com.game_x"}},
    {macos: {signingIdentity: "x"}}, {macos: "com.example.game"}]) {
    const result = normalizeProject({project: {name: "Brand", distribution: invalid}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
});

test("distribution.signing names tools and identities but refuses secrets", () => {
  const signing = {
    windows: {tool: "signtool", timestampUrl: "http://timestamp.digicert.com", description: "光之軌跡",
      descriptionUrl: "https://hikari.example"},
    macos: {identity: "Developer ID Application: Hikari Works (ABCDE12345)", teamId: "ABCDE12345",
      entitlements: "signing/game.entitlements", notarize: true},
    ios: {identity: "Apple Distribution: Hikari Works (ABCDE12345)", teamId: "ABCDE12345",
      provisioningProfile: "signing/Hikari.mobileprovision"},
  };
  const ios = {bundleIdentifier: "jp.hikari-works.game", displayName: "Hikari", orientation: "landscape",
    minimumOsVersion: "16.0", icon: "Assets/Branding/icon.png", multitasking: false};
  const normalized = normalizeProject({project: {name: "Brand", distribution: {signing, ios}},
    sourceFiles: {"Story/main.pxstory": "こんにちは。\n"}});
  assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
  assert.deepEqual(normalized.value?.distribution?.signing, signing);
  for (const valid of [{windows: {tool: "osslsigncode", timestampUrl: "none"}},
    {windows: {certificateSha1: "0123456789abcdef0123456789ABCDEF01234567"}},
    {windows: {tool: "azure-trusted-signing", azure: {endpoint: "https://weu.codesigning.azure.net",
      account: "hikari-signing", certificateProfile: "public-trust"}}}]) {
    const result = normalizeProject({project: {name: "Brand", distribution: {signing: valid}}});
    assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  }
  const message = (signingValue: unknown) => normalizeProject({project: {name: "Brand",
    distribution: {signing: signingValue}}}).diagnostics.map(({message: text}) => text).join("\n");
  assert.match(message({windows: {pfxPassword: "hunter2"}}), /must not contain pfxPassword: .*environment variables/u);
  assert.match(message({windows: {pfx: "cert.pfx"}}), /must not contain pfx/u);
  assert.match(message({macos: {p12: "id.p12"}}), /must not contain p12/u);
  assert.match(message({apiKey: "x"}), /must not contain apiKey/u);
  for (const invalid of [{windows: {tool: "jsign"}}, {windows: {timestampUrl: "ftp://x"}},
    {windows: {certificateSha1: "abc"}}, {windows: {tool: "osslsigncode", certificateSha1: "0".repeat(40)}},
    {windows: {tool: "azure-trusted-signing"}}, {windows: {azure: {endpoint: "https://x", account: "a1", certificateProfile: "p1"}}},
    {windows: {tool: "azure-trusted-signing", azure: {endpoint: "http://insecure", account: "a1", certificateProfile: "p1"}}},
    {macos: {identity: "-"}}, {macos: {teamId: "short"}}, {macos: {entitlements: "../x.plist"}},
    {macos: {provisioningProfile: "a.mobileprovision"}}, {ios: {notarize: true}}, {ios: {provisioningProfile: "x.txt"}},
    {android: {}}, "sign"]) {
    const result = normalizeProject({project: {name: "Brand", distribution: {signing: invalid}}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
  for (const invalid of [{bundleIdentifier: "game"}, {orientation: "sideways"}, {minimumOsVersion: "12.0"},
    {icon: "icon.ico"}, {multitasking: "yes"}, {displayName: ""}, {launchImage: "x.png"}]) {
    const result = normalizeProject({project: {name: "Brand", distribution: {ios: invalid}}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
});

test("distribution.android validates identity, icon and password-free keystore settings", () => {
  const android = {applicationId: "com.example.hikari", versionCode: 7, versionName: "1.2.0",
    label: "Hikari's Day", icon: "Assets/Branding/icon.png",
    keystore: {path: "../keys/release.jks", alias: "upload",
      storePasswordEnv: "HIKARI_STORE_PASSWORD", keyPasswordEnv: "HIKARI_KEY_PASSWORD"}};
  const normalized = normalizeProject({project: {name: "Brand", distribution: {android}},
    sourceFiles: {"Story/main.pxstory": "こんにちは。\n"}});
  assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
  assert.deepEqual(normalized.value?.distribution?.android, android);
  const keystore = android.keystore;
  for (const invalid of [{applicationId: "hikari"}, {applicationId: "com.1example.game"},
    {applicationId: "com.example-game.app"}, {versionCode: 0}, {versionCode: 1.5},
    {versionName: ""}, {label: "two\nlines"}, {icon: "Assets/icon.ico"}, {icon: "../icon.png"},
    {keystore: {...keystore, storePassword: "hunter2"}}, {keystore: {...keystore, password: "x"}},
    {keystore: {...keystore, storePasswordEnv: "NOT-A-NAME"}}, {keystore: {path: "k.jks"}},
    {packageName: "com.example.game"}, "com.example.game"]) {
    const result = normalizeProject({project: {name: "Brand", distribution: {android: invalid}}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
  const leaked = normalizeProject({project: {name: "Brand",
    distribution: {android: {keystore: {...keystore, keyPassword: "hunter2"}}}}});
  assert.match(leaked.diagnostics[0]?.message ?? "", /must not contain keyPassword/u);
});

test("distribution.transcode validates image, audio and exclude settings", () => {
  for (const transcode of [
    {images: {format: "webp"}},
    {images: {format: "webp", quality: "lossless", effort: 6}, exclude: ["Assets/UI/**"]},
    {audio: {format: "opus", bitrate: 64}},
    {images: {format: "webp", quality: 85}, audio: {format: "vorbis", quality: -1}},
  ]) {
    const normalized = normalizeProject({project: {name: "Small", distribution: {transcode}},
      sourceFiles: {"Story/main.pxstory": "こんにちは。\n"}});
    assert.equal(normalized.valid, true, JSON.stringify(normalized.diagnostics));
    assert.deepEqual(normalized.value?.distribution?.transcode, transcode);
    assert.equal("distribution" in (normalized.value?.project ?? {}), false);
  }
  for (const invalid of [true, {}, {video: {}}, {images: {}}, {images: {format: "avif"}},
    {images: {format: "webp", quality: 0}}, {images: {format: "webp", quality: 90.5}},
    {images: {format: "webp", quality: "best"}}, {images: {format: "webp", effort: 7}},
    {images: {format: "webp", alpha: false}}, {audio: {format: "mp3"}},
    {audio: {format: "opus", bitrate: 512}}, {audio: {format: "opus", quality: 5}},
    {audio: {format: "vorbis", quality: 11}}, {audio: {format: "vorbis", bitrate: 96}},
    {images: {format: "webp"}, exclude: "Assets/UI/**"},
    {images: {format: "webp"}, exclude: ["../Assets/**"]},
    {images: {format: "webp"}, exclude: ["Assets\\UI\\*.png"]},
    {images: {format: "webp"}, exclude: ["/Assets/**"]}, {images: {format: "webp"}, exclude: [""]}]) {
    const result = normalizeProject({project: {name: "Small", distribution: {transcode: invalid}}});
    assert.deepEqual(result.diagnostics.map(({code}) => code), ["PXBUILD1065"], JSON.stringify(invalid));
  }
});

test("project compile resolves storyAssets against included resources", () => {
  const result = compileProject({
    project: {name: "Roots", resourceIncludes: ["Assets"], storyAssets: {bg: ["Assets/bg"]}},
    sourceFiles: {"Story/main.pxstory": "[bg school]\nこんにちは。\n"},
    resolveResourceInclude: () => ["Assets/bg/school.png"],
    resourceExists: () => true,
  });
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const operation = result.artifact!.runtimeIr.operations.find(({kind}) => kind === "background");
  assert.equal(operation?.arguments.asset, "Assets/bg/school.png");
});

test("act, se.stop, voice.stop, and window shake lower to typed operations", () => {
  const ops = operations(
    "[show yuki smile]\n[act yuki nod]\n[act yuki float duration=2s loop=-1 size=6 ease=inout]\n" +
    "@yuki[act=hop] わっ\n[act yuki stop]\n[se.stop duration=500ms]\n[voice.stop]\n" +
    "[shake 300ms 5 target=window]\n", {characters: [yuki]});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.preset ?? args.fade ?? args.target ?? ""]), [
    ["showCharacter", ""], ["actorAction", "nod"], ["actorAction", "float"],
    ["actorAction", "hop"], ["dialogue", ""], ["actorAction", "stop"],
    ["stopSoundEffect", "500ms"], ["stopVoice", ""], ["shake", "window"],
  ]);
  assert.equal(ops[1]!.arguments.character, yuki.id);
  assert.deepEqual(ops[2]!.arguments, {character: yuki.id, preset: "float",
    size: "6", time: "2s", loop: "-1", ease: "inout"});
  assert.equal(ops[3]!.sourceId, `${ops[4]!.sourceId}/actorAction`);
});

test("act targets the background and image layers", () => {
  const ops = operations(
    "[bg school]\n[image cg4 ev01 zoom=0.5]\n[act bg shake-head size=10 duration=100ms loop=-1]\n" +
    "[act image=cg4 float duration=120s loop=-1]\n[act image=cg4 stop]\n[act character=yuki nod]\n",
    {characters: [yuki], storyAssets: assets});
  assert.deepEqual(ops.filter(({kind}) => kind === "actorAction").map(({arguments: args}) => args), [
    {image: "$bg", preset: "shake-head", size: "10", time: "100ms", loop: "-1"},
    {image: "cg4", preset: "float", time: "120s", loop: "-1"},
    {image: "cg4", preset: "stop"},
    {character: yuki.id, preset: "nod"},
  ]);
});

test("image actions name a layer and warn when no [image] shows it", () => {
  const result = compileStory(parseStory("[act image=cg9 float]\n", "Story/short.pxstory"),
    {documentId: "short"});
  assert.equal(result.valid, true);
  assert.deepEqual(result.diagnostics.map(({code, severity}) => [code, severity]),
    [["PXSTORY1176", "warning"]]);
  assert.ok(codes("[act image=\"cg 9\" float]\n").includes("PXSTORY1174"));
  assert.ok(codes("[act character=yuki image=cg1 nod]\n", {characters: [yuki]}).includes("PXSTORY1175"));
  assert.ok(codes("[act preset=nod]\n").includes("PXSTORY1112"));
  assert.ok(codes("[act bg moonwalk]\n").includes("PXSTORY1170"));
});

test("act rejects unknown presets and out-of-range parameters", () => {
  const context = {characters: [yuki]};
  assert.ok(codes("[act yuki moonwalk]\n", context).includes("PXSTORY1170"));
  assert.ok(codes("[act yuki nod duration=601s]\n", context).includes("PXSTORY1172"));
  assert.ok(codes("[act yuki nod loop=0]\n", context).includes("PXSTORY1173"));
  assert.ok(codes("[act kei nod]\n", context).includes("PXSTORY1113"));
  assert.ok(codes("@直哉[act=nod] hi\n").includes("PXSTORY1162"));
  assert.ok(codes("[shake 300ms target=hud]\n").includes("PXSTORY1139"));
});

test("unquoted display names resolve to the registered character that uses them", () => {
  const ops = operations("[show 雪 smile left]\n@雪[act=nod]「おはよう」\n@直哉「やあ」\n@\"雪\" quoted stays literal\n",
    {characters: [yuki]});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.character ?? "", args.speaker ?? ""]), [
    ["showCharacter", yuki.id, ""], ["actorAction", yuki.id, ""],
    ["dialogue", yuki.id, "雪"], ["dialogue", "", "直哉"], ["dialogue", "", "雪"],
  ]);
  // A display name shared by two characters is ambiguous and stays literal.
  const twin = {...yuki, id: "66666666-6666-4666-8666-666666666666", aliases: ["yuki2"]};
  const shared = operations("@雪「どっち？」\n", {characters: [yuki, twin]});
  assert.equal(shared[0]!.arguments.character, "");
});

test("inline text styles stay in dialogue text and are checked", () => {
  const source = "@直哉「[size=150%]ぎゃあ[/size]」\n" +
    "[narrate text=\"[b]太字[/b]と[color=#FF000080]赤[/color]と[ruby=よみ]読[/ruby]\"]\n" +
    "[font=Assets/Fonts/hand.otf][i]手書き[/i][/font]です。\n";
  const document = parseStory(source, "Story/short.pxstory");
  const result = compileStory(document, {documentId: "short"});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.diagnostics, []);
  assert.deepEqual(result.runtimeIr!.operations.map(({arguments: args}) => args.text), [
    "「[size=150%]ぎゃあ[/size]」",
    "[b]太字[/b]と[color=#FF000080]赤[/color]と[ruby=よみ]読[/ruby]",
    "[font=Assets/Fonts/hand.otf][i]手書き[/i][/font]です。",
  ]);
  assert.ok(result.resourceDependencies?.includes("Assets/Fonts/hand.otf"));
});

test("inline text style mistakes are reported on their line", () => {
  const diagnostics = (source: string) => compileStory(parseStory(source, "Story/short.pxstory"),
    {documentId: "short"}).diagnostics.map(({code, severity}) => [code, severity]);
  assert.deepEqual(diagnostics("@a [size=0]x[/size]\n"), [["PXSTORY1181", "error"]]);
  assert.deepEqual(diagnostics("@a [size=500%]x[/size]\n"), [["PXSTORY1181", "error"]]);
  assert.deepEqual(diagnostics("@a [color=red]x[/color]\n"), [["PXSTORY1181", "error"]]);
  assert.deepEqual(diagnostics("@a [b]x\n"), [["PXSTORY1182", "warning"]]);
  assert.deepEqual(diagnostics("@a x[/i]\n"), [["PXSTORY1182", "warning"]]);
  assert.deepEqual(diagnostics("@a x[glow]y\n"), [["PXSTORY1180", "warning"]]);
  assert.deepEqual(diagnostics("@a x[wave]y\n"), [["PXSTORY1182", "warning"]]);
  assert.deepEqual(diagnostics("@a [ruby=よ][b]読[/b][/ruby]\n"),
    [["PXSTORY1184", "warning"], ["PXSTORY1184", "warning"]]);
  assert.deepEqual(diagnostics("@a [font=../x.otf]x[/font]\n"), [["PXSTORY1183", "error"]]);
  assert.deepEqual(diagnostics("@a [b]x[/b][br][size=40]y[/size]\n"), []);
});

test("macros expand at the call with parameters and defaults", () => {
  const source = [
    "[macro scream who line volume=150%]",
    "[shake 300ms 6 target=window]",
    "@%who [size=%volume]%line[/size]",
    "[endmacro]",
    "*top",
    "[scream 直哉 「ぎゃあ」]",
    "[scream who=藍 line=「100%本気」 volume=200%]",
    "",
  ].join("\n");
  const document = parseStory(source, "Story/short.pxstory");
  const result = compileStory(document, {documentId: "short"});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const ops = result.runtimeIr!.operations;
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.speaker ?? "", args.text ?? ""]), [
    ["label", "", ""],
    ["shake", "", ""],
    ["dialogue", "直哉", "[size=150%]「ぎゃあ」[/size]"],
    ["shake", "", ""],
    ["dialogue", "藍", "[size=200%]「100%本気」[/size]"],
  ]);
  // Source maps point at the call; ids derive from the call and the body line.
  const call = document.nodes.find((node) => node.name === "scream")!;
  assert.equal(result.sourceMap!.mappings[2]!.startLine, 6);
  assert.equal(ops[1]!.sourceId, `${call.id}/m0`);
  assert.equal(ops[2]!.sourceId, `${call.id}/m1`);
  assert.equal(new Set(ops.map(({sourceId}) => sourceId)).size, ops.length);
});

test("the sidecar entry of a macro call pins its whole expansion", () => {
  const source = "[macro pair]\n一行目\n二行目\n[endmacro]\n[id intro]\n[pair]\n";
  const ops = sidecarOperations(source);
  assert.deepEqual(ops.map(({kind}) => kind), ["narration", "narration"]);
  assert.match(ops[0]!.sourceId, /^story-[0-9a-f]+\/m0$/u);
  // A line added before the call keeps the pinned ids once the sidecar is synced.
  const moved = sidecarOperations(source, (text) => text.replace("[macro", "前置き。\n[macro"));
  assert.deepEqual(moved.slice(1).map(({sourceId}) => sourceId), ops.map(({sourceId}) => sourceId));
  // Written in the Story, the [id] line is an error even before a macro call.
  assert.ok(codes(source).includes("PXSTORY1419"));
});

test("macro mistakes are reported at the definition or the call", () => {
  assert.ok(codes("[macro a]\nx\n").includes("PXSTORY1190"));
  assert.ok(codes("[endmacro]\n").includes("PXSTORY1190"));
  assert.ok(codes("[macro bg]\nx\n[endmacro]\n").includes("PXSTORY1191"));
  assert.ok(codes("[macro a]\nx\n[endmacro]\n[macro a]\ny\n[endmacro]\n").includes("PXSTORY1191"));
  assert.ok(codes("[macro a b b]\nx\n[endmacro]\n").includes("PXSTORY1192"));
  assert.ok(codes("[macro a]\n*here\n[endmacro]\n").includes("PXSTORY1193"));
  assert.ok(codes("[macro a]\n[a]\n[endmacro]\n[a]\n").includes("PXSTORY1194"));
  assert.ok(codes("[macro ping]\n[pong]\n[endmacro]\n[macro pong]\n[ping]\n[endmacro]\n[ping]\n")
    .includes("PXSTORY1194"));
  assert.ok(codes("[macro b]\nx\n[endmacro]\n").includes("PXSTORY1191"));
  assert.ok(codes("[macro a who]\n@%who hi\n[endmacro]\n[a]\n").includes("PXSTORY1195"));
  assert.ok(codes("[macro a]\nx\n[endmacro]\n[a extra]\n").includes("PXSTORY1195"));
  assert.ok(codes("[macro a]\nx\n[endmacro]\n[a who=x]\n").includes("PXSTORY1195"));
  // Errors inside the expanded body land on the call.
  const result = compileStory(parseStory("[macro a who]\n[act %who moonwalk]\n[endmacro]\n\n[a yuki]\n",
    "Story/short.pxstory"), {documentId: "short"});
  const bad = result.diagnostics.find(({severity}) => severity === "error")!;
  assert.equal(bad.span?.start.line, 5);
});

test("nested macros expand with distinct ids and are not identity map entries", () => {
  const source = "[macro inner x]\n%x\n[endmacro]\n[macro outer]\n[inner 一]\n[inner 二]\n[endmacro]\n[outer]\n[outer]\n";
  const ops = operations(source);
  assert.deepEqual(ops.map(({text}) => text), ["一", "二", "一", "二"]);
  assert.equal(new Set(ops.map(({sourceId}) => sourceId)).size, 4);
  assert.match(ops[1]!.sourceId, /\/m1\/m0$/u);
});

test("sound effects play and stop per channel", () => {
  const ops = operations(
    "[se se001]\n[se se002 channel=2 loop=true fade=500ms volume=40]\n[se se003 channel=3]\n" +
    "[se.stop channel=2 duration=300ms]\n[se.stop]\n", {storyAssets: createStoryAssetIndex({se: ["Assets/se"]},
      ["Assets/se/se001.ogg", "Assets/se/se002.ogg", "Assets/se/se003.ogg"])});
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args]), [
    ["soundEffect", {asset: "Assets/se/se001.ogg"}],
    ["soundEffect", {asset: "Assets/se/se002.ogg", fade: "500ms", loop: "true", volume: "40", channel: "2"}],
    ["soundEffect", {asset: "Assets/se/se003.ogg", channel: "3"}],
    ["stopSoundEffect", {fade: "300ms", channel: "2"}],
    ["stopSoundEffect", {}],
  ]);
  assert.ok(codes("[se Assets/a.ogg loop=true]\n").includes("PXSTORY1147"));
  assert.ok(codes("[se Assets/a.ogg fade=1s]\n").includes("PXSTORY1146"));
  assert.ok(codes("[se Assets/a.ogg channel=0]\n").includes("PXSTORY1177"));
  assert.ok(codes("[se Assets/a.ogg channel=65]\n").includes("PXSTORY1177"));
  assert.ok(codes("[se.stop channel=x]\n").includes("PXSTORY1177"));
});

test("nvl, nvl.clear and adv switch the text mode", () => {
  const ops = operations("[nvl]\n一行目。\n[nvl.clear]\n二行目。\n[adv]\n");
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args.mode ?? args.text]), [
    ["textMode", "nvl"], ["narration", "一行目。"], ["textMode", "clear"],
    ["narration", "二行目。"], ["textMode", "adv"],
  ]);
  assert.ok(codes("[nvl clear=true]\n").includes("PXSTORY1017"));
});

test("face= picks the message-window face for one line", () => {
  const faced: CharacterDocument = {...yuki, expressions: [
    {...yuki.expressions[0]!, faceAssetId: "66666666-6666-4666-8666-666666666666"},
    yuki.expressions[1]!,
  ]};
  const ops = operations("@yuki[face=smile] やあ。\n@yuki[face=none] ……。\n@yuki 普通。\n",
    {characters: [faced]});
  assert.deepEqual(ops.map(({arguments: args}) => args.face), [
    "22222222-2222-4222-8222-222222222222", "none", undefined]);
  const warned = compileStory(parseStory("@yuki[face=angry] むっ。\n", "Story/short.pxstory"),
    {documentId: "short", characters: [faced]});
  assert.deepEqual(warned.diagnostics.map(({code, severity}) => [code, severity]),
    [["PXSTORY1163", "warning"]]);
  assert.ok(codes("@yuki[face=sad] x\n", {characters: [faced]}).includes("PXSTORY1114"));
  assert.ok(codes("@\"A\"[face=smile] x\n").includes("PXSTORY1162"));
});

test("hud time sets the open and close fade", () => {
  const ops = operations("[hud visible=false duration=500ms]\n[hud true 0]\n[hud visible=true]\n");
  assert.deepEqual(ops.map(({arguments: args}) => args), [
    {visible: "false", time: "500ms"}, {visible: "true", time: "0"}, {visible: "true"}]);
  assert.ok(codes("[hud visible=false duration=soon]\n").includes("PXSTORY1153"));
  assert.ok(codes("[hud visible=false duration=11s]\n").includes("PXSTORY1153"));
});

test("shake dir= and count= select the Artemis quake", () => {
  const ops = operations("[shake 630ms 6 dir=r]\n[shake 330ms 4 dir=h count=5 target=window]\n[shake 300ms 5]\n");
  assert.deepEqual(ops.map(({arguments: args}) => args), [
    {duration: "630ms", amplitude: "6", dir: "r"},
    {duration: "330ms", amplitude: "4", target: "window", dir: "h", count: "5"},
    {duration: "300ms", amplitude: "5"},
  ]);
  assert.ok(codes("[shake 300ms dir=x]\n").includes("PXSTORY1154"));
  assert.ok(codes("[shake 300ms count=3]\n").includes("PXSTORY1154"));
  assert.ok(codes("[shake 300ms dir=v count=0]\n").includes("PXSTORY1154"));
});

test("show and move turn a character with rotate", () => {
  const ops = operations("[show yuki smile center rotate=-90]\n[move yuki rotate=0 duration=1s]\n",
    {characters: [yuki]});
  assert.equal(ops[0]!.arguments.rotate, "-90");
  assert.deepEqual(ops[1]!.arguments, {mode: "move", target: yuki.id, rotate: "0", duration: "1s"});
  assert.ok(codes("[show yuki rotate=left]\n", {characters: [yuki]}).includes("PXSTORY1155"));
  assert.ok(codes("[move yuki rotate=x]\n", {characters: [yuki]}).includes("PXSTORY1155"));
});

test("auto and skip controls lower to typed operations", () => {
  const ops = operations("[auto on speed=20 wait=2500ms lock=true]\n[auto off]\n[auto on]\n" +
    "[skip.stop]\n[skip.disable]\n[skip.enable]\n");
  assert.deepEqual(ops.map(({kind, arguments: args}) => [kind, args]), [
    ["autoMode", {mode: "on", speed: "20", wait: "2500ms", lock: "true"}],
    ["autoMode", {mode: "off"}],
    ["autoMode", {mode: "on"}],
    ["skipControl", {op: "stop"}], ["skipControl", {op: "disable"}], ["skipControl", {op: "enable"}],
  ]);
  for (const bad of ["[auto]\n", "[auto off lock=true]\n", "[auto on speed=1500]\n",
    "[auto on wait=2m]\n", "[auto on lock=yes]\n"])
    assert.ok(codes(bad).includes("PXSTORY1156"), bad);
});
