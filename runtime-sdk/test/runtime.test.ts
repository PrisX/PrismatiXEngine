import {createPrismatiXContext, defineAction, defineCommand, defineScreenTransition} from "../src/index.js";
import type {PrismatiXEngine, RuntimeValue} from "../src/index.js";

const calls: string[] = [];
const variables = new Map<string, RuntimeValue>();
const uiData = new Map<string, RuntimeValue>();
const eventHandlers = new Map<string, Array<(payload: RuntimeValue) => void | Promise<void>>>();
let dialogueText = "Hel";
let commandHandler: ((args: Record<string, RuntimeValue>) => unknown) | undefined;
let actionHandler: ((args: Record<string, RuntimeValue>, context: {preview: boolean}) => unknown) | undefined;

const engine = {
  log: () => undefined,
  RegisterCommand: (_id: string, handler: (args: Record<string, RuntimeValue>) => unknown) => { commandHandler = handler; },
  RegisterAction: (_id: string, handler: (args: Record<string, RuntimeValue>, context: {preview: boolean}) => unknown) => { actionHandler = handler; },
  on: (event: string, handler: (payload: RuntimeValue) => void | Promise<void>) => {
    const handlers = eventHandlers.get(event) ?? [];
    handlers.push(handler);
    eventHandlers.set(event, handlers);
  },
  emit: async (_event: string, payload?: RuntimeValue) => { calls.push(`emit:${JSON.stringify(payload)}`); },
  On: (event: string, handler: (payload: RuntimeValue) => void | Promise<void>) => {
    const handlers = eventHandlers.get(event) ?? [];
    handlers.push(handler);
    eventHandlers.set(event, handlers);
  },
  Emit: async () => undefined,
  GetVariable: (name: string) => variables.get(name),
  SetVariable: (name: string, value: RuntimeValue, scope?: string) => { variables.set(name, value); calls.push(`var:${name}:${scope ?? "session"}`); },
  ResourceExists: (path: string) => path === "Assets/ok.txt",
  ReadResourceText: () => "ok",
  PushRoute: (route: string) => { calls.push(`push:${route}`); return true; },
  ReplaceRoute: () => true,
  BackRoute: () => true,
  ShowModal: () => true,
  CloseModal: (transition?: {preset?: string}, route?: string) => {
    calls.push(`close:${route ?? ""}:${transition?.preset ?? ""}`);
    return true;
  },
  IsRouteOpen: (route: string) => route === "inventory",
  ShowPrompt: async (route: string) => { calls.push(`prompt:${route}`); return "knife"; },
  AwaitPrompt: (route: string) => ({kind: "prompt", route} as const),
  ResolvePrompt: (value: RuntimeValue, route?: string) => {
    calls.push(`resolve:${JSON.stringify(value)}:${route ?? ""}`);
    return true;
  },
  WaitInput: async (actions: string | readonly string[]) => {
    calls.push(`wait-input:${[actions].flat().join(",")}`);
    return "advance";
  },
  AwaitInput: (actions: string | readonly string[]) => ({kind: "input", actions: [actions].flat().join(",")} as const),
  ExtensionFolder: () => "Content/Extensions/inv",
  PlayAudioBytes: (bytes: Uint8Array, bus?: string) => { calls.push(`bytes:${bytes.length}:${bus ?? "sound-effect"}`); return 7; },
  GetVoiceLevel: () => 0.25,
  HasExtension: (id: string) => id === "inv",
  ListExtensions: () => ["inv", "cal"],
  JumpStory: (label: string) => { calls.push(`jump:${label}`); },
  CallStory: (label: string) => { calls.push(`call:${label}`); },
  SetUiData: (path: string, value: RuntimeValue) => { uiData.set(path, value); calls.push(`ui-data:${path}`); return true; },
  GetUiData: (path: string) => uiData.get(path) ?? null,
  SetRouteTransition: (outgoing: string, incoming: string) => { calls.push(`route-effect:${outgoing}:${incoming}`); return true; },
  HasSeen: () => false,
  MarkSeen: () => undefined,
  ClearCount: () => 0,
  CGUnlocked: () => false,
  SceneUnlocked: () => false,
  UnlockCG: () => undefined,
  UnlockScene: () => undefined,
  GetDialogue: () => ({
    active: true, speaker: "Yuki", fullText: "Hello", displayText: dialogueText,
    voice: "Assets/Voice/001.ogg", currentChar: dialogueText.length, totalChars: 5,
    progress: dialogueText.length / 5, finished: dialogueText === "Hello",
    textColor: {r: 245, g: 248, b: 255, a: 255},
    outlineColor: {r: 0, g: 0, b: 0, a: 255}, effect: "wave", effectProgress: 0.4,
  }),
  GetChoices: () => [{index: 0, text: "Go", target: "route-a", label: "route-a", sourceId: "story", operationId: "choice-1"}],
  AdvanceDialogue: () => { calls.push("advance"); return true; },
  Say: async (text: string, speaker?: string, character?: string, voice?: string, textId?: string) => {
    calls.push(`say:${text}:${speaker ?? ""}:${character ?? ""}:${voice ?? ""}:${textId ?? ""}`);
  },
  SelectChoice: (index: number) => { calls.push(`choice:${index}`); return index === 0; },
  GetBacklog: () => [{sequence: 17, speaker: "Yuki", text: "Hello", voice: "Assets/Voice/001.ogg", isChoice: false, sourceId: "story", operationId: "line-1"}],
  ReplayBacklogVoice: (sequence: number) => { calls.push(`replay:${sequence}`); return sequence === 17; },
  RollbackBacklog: (sequence: number) => { calls.push(`rollback:${sequence}`); return sequence === 17; },
  GetSettings: () => ({
    bgmVolume: 96, seVolume: 110, voiceVolume: 128, textSpeedMs: 28,
    autoWaitMs: 1400, skipReadOnly: true,
    fullscreen: false, windowWidth: 1280, windowHeight: 720, language: "zh-TW",
    textScale: 1, highContrast: false, reducedMotion: false, selfVoicing: false,
    supportedLocales: ["zh-TW", "ja-JP"], custom: {routeHints: true},
  }),
  SetSetting: (name: string, value: RuntimeValue) => { calls.push(`setting:${name}:${JSON.stringify(value)}`); return true; },
  PlaySE: () => undefined,
  PlayVoice: (path: string) => { calls.push(`voice:${path}`); },
  StopVoice: () => { calls.push("voice-stop"); },
  PlayBGM: (path: string) => { calls.push(`bgm:${path}`); },
  StopBGM: () => undefined,
  SetBGMVolume: (volume: number) => { calls.push(`bgm-volume:${volume}`); },
  SetSEVolume: () => undefined,
  SetVoiceVolume: () => undefined,
  SetAmbienceVolume: () => undefined,
  PlayAmbience: () => undefined,
  StopAmbience: () => undefined,
  PlayAudio: () => 11,
  PauseAudio: (handle: number) => handle === 11,
  ResumeAudio: (handle: number) => handle === 11,
  StopAudio: (handle: number) => handle === 11,
  SeekAudio: (handle: number) => handle === 11,
  GetAudioStatus: () => "playing" as const,
  GetAudioPlayback: () => null,
  Save: (slot: number) => { calls.push(`save:${slot}`); return true; },
  Load: (slot: number) => slot === 3,
  Autosave: () => true,
  DeleteSave: () => true,
  QuerySave: (slot: number) => ({slot, exists: true, chapter: "chapter-1", timestamp: 7, hasThumbnail: true}),
  ListSaves: () => [],
  PlayVideo: (path: string) => { calls.push(`video:${path}`); return 11; },
  PauseVideo: () => true,
  ResumeVideo: () => true,
  StopVideo: () => true,
  SkipVideo: () => true,
  GetVideoStatus: () => "completed" as const,
  GetVideoError: () => "",
  SetBackground: (path: string) => { calls.push(`bg:${path}`); },
  SetBackgroundWipe: (_path: string, _rule: string, duration?: number, softness?: number) => {
    calls.push(`wipe:${duration}:${softness}`);
    return 5;
  },
  SetCharacter: () => undefined,
  ClearCharacter: () => undefined,
  ClearCharacters: (transition?: boolean) => { calls.push(`clearCharacters:${transition}`); },
  MoveCharacter: () => undefined,
  SetLayer: () => undefined,
  SetLayerTransform: (_name: string, _image: string, _x?: number, _y?: number, scaleX?: number, scaleY?: number, rotation?: number) => { calls.push(`layer:${scaleX}:${scaleY}:${rotation}`); },
  ClearLayer: () => undefined,
  SetStageGroup: () => true,
  SetStageNodeParent: () => true,
  SetStageNodeTransform: () => true,
  SetStageNodeOrder: () => true,
  SetStageNodeVisibility: () => true,
  SetStageNodeEffect: () => true,
  ClearStageNodeEffect: () => undefined,
  RemoveStageNode: () => undefined,
  SetParticleEmitter: () => true,
  ClearParticleEmitter: () => undefined,
  Shake: () => undefined,
  SetCamera: (x: number, y: number, zoom: number) => { calls.push(`camera:${x}:${y}:${zoom}`); },
  MoveCamera: (options: {zoom?: number; blur?: number}) => { calls.push(`camera-to:${options.zoom}:${options.blur}`); },
  PlayCameraMove: (move: string) => { calls.push(`camera-move:${move}`); return 1.2; },
  SetDepth: (target: string, depth: number) => { calls.push(`depth:${target}:${depth}`); },
  GetCamera: () => ({x: 0, y: 0, zoom: 1, rotate: 0, focus: 0, blur: 0, sway: 0, moving: false, depths: {}}),
  SetScreenEffect: (effect: string, amount: number) => { calls.push(`stage-effect:${effect}:${amount}`); },
  ClearScreenEffect: () => undefined,
  SetCustomEffect: (effect: string, progress: number, parameters?: unknown) => {
    calls.push(`custom-effect:${effect}:${progress}:${JSON.stringify(parameters)}`);
  },
  ClearCustomEffect: () => undefined,
  Animate: (target: string) => target === "yuki",
  LoadAnimation: () => "11111111-1111-4111-8111-111111111111",
  PlayAnimation: () => 7,
  CancelAnimation: (handle: number) => handle === 7,
  PauseAnimation: (handle: number) => handle === 7,
  ResumeAnimation: (handle: number) => handle === 7,
  SeekAnimation: (handle: number) => handle === 7,
  FinishAnimation: (handle: number) => handle === 7,
  GetAnimationStatus: () => "playing" as const,
  GetAnimationError: () => "",
  RegisterScreenEffect: (id: string, plan: {operator: string}) => { calls.push(`register-effect:${id}:${plan.operator}`); return true; },
  PlayScreenEffect: () => 9,
  StopScreenEffect: () => true,
  CancelScreenEffect: () => true,
  IsScreenEffectPlaying: () => false,
  GetScreenEffectStatus: () => "completed" as const,
  AwaitSeconds: (seconds: number) => ({kind: "timer", seconds} as const),
  AwaitAnimation: (handle: number) => ({kind: "animation", handle} as const),
  AwaitScreenEffect: (handle: number) => ({kind: "screen-effect", handle} as const),
  AwaitVideo: (handle: number) => ({kind: "video", handle} as const),
  AwaitAudio: (handle: number) => ({kind: "audio", handle} as const),
  WaitAnimation: async () => undefined,
  WaitScreenEffect: async () => undefined,
  WaitVideo: async (handle: number) => { calls.push(`video-wait:${handle}`); },
  WaitAudio: async (handle: number) => { calls.push(`audio-wait:${handle}`); },
  WaitSeconds: async (seconds: number) => { calls.push(`wait:${seconds}`); },
  DebugPoint: async () => undefined,
  GetMouseX: () => 12,
  GetMouseY: () => 24,
  GetLeftClick: () => true,
  GetRightClick: () => false,
  GetPlatform: () => ({os: "windows", mobile: false}),
  IsInputActionPressed: (action: string) => action === "advance",
  IsInputActionDown: () => false,
  GetInputEvents: () => [{id: 23, frame: 4, type: "action", pointerId: 0,
    button: "none", x: 0, y: 0, deltaX: 0, deltaY: 0,
    text: "", action: "sample.interact"}] as const,
  ConsumeInputEvent: () => true,
  SuppressInputDefault: () => true,
  RegisterInputAction: () => true,
  SetInputActionContext: () => true,
  PushInputContext: () => true,
  PopInputContext: () => true,
  GetInputContexts: () => ["global", "game"],
  BindInputKey: () => true,
  GetInputKeyBindings: () => [44],
  GetInputWheelBinding: () => ({direction: "up" as const, threshold: 1.5}),
  SetInputWheelBinding: () => true,
  GetInputKeyCode: () => 58,
  GetInputKeyName: () => "F1",
  RebindInputKey: () => ({status: "applied" as const, conflicts: []}),
  AddInputKeyBinding: () => ({status: "applied" as const, conflicts: []}),
  RemoveInputKeyBinding: () => true,
  BeginInputKeyCapture: () => true,
  IsInputKeyCaptureActive: () => true,
  TakeCapturedInputKey: () => 58,
  CancelInputKeyCapture: () => undefined,
  IsNamedInputActionPressed: () => false,
  IsNamedInputActionDown: () => false,
  RegisterStateProvider: () => undefined,
  GetLogicalSize: () => ({w: 1280, h: 720}),
  UpsertRenderNode: () => true,
  RemoveRenderNode: () => true,
  ClearRenderNodes: () => undefined,
  DrawImage: () => undefined,
  DrawAuto: (_path: string, mode: number) => { calls.push(`auto:${mode}`); },
  DrawRect: () => undefined,
  DrawRoundedRect: () => undefined,
  DrawText: (_text: string, _x: number, _y: number, font: string, size: number) => { calls.push(`text:${font}:${size}`); },
  MeasureText: (_text: string, _font: string, size: number) => ({w: size * 2, h: size}),
} as unknown as PrismatiXEngine;

Object.defineProperty(globalThis, "DisplayMode", {
  configurable: true,
  value: Object.freeze({
    TopLeft: 0, TopRight: 1, BottomLeft: 2, BottomRight: 3,
    Top: 4, Bottom: 5, Left: 6, Right: 7, Center: 8,
    FitWidthBottom: 9, Fit: 10, Fill: 11,
  }),
});

const ctx = createPrismatiXContext(engine);
ctx.variables.set("affection", 12, "profile");
if (ctx.variables.get("affection") !== 12) throw new Error("variables facade is not wired");
if (!ctx.assets.exists("Assets/ok.txt")) throw new Error("asset facade is not wired");
ctx.ui.push("settings");
ctx.ui.setTransition("title", "hud", {preset: "tile", durationSeconds: 0.8});
if (!ctx.ui.setData("ext.map.title", "桜丘町") || ctx.ui.getData("ext.map.title") !== "桜丘町" ||
    ctx.ui.getData("ext.map.none") !== null)
  throw new Error("screen data facade is not wired");
// An extension's own UI text: the player's language from strings.<key>, else the fallback.
uiData.set("strings.ext.map.close", "閉じる");
if (ctx.ui.text("ext.map.close") !== "閉じる" || ctx.ui.text("ext.map.none") !== "ext.map.none" ||
    ctx.ui.text("ext.map.none", "Close") !== "Close")
  throw new Error("ui.text is not wired");
if (ctx.session.dialogue().speaker !== "Yuki" || ctx.session.choices()[0]?.target !== "route-a" ||
    !ctx.session.advance() || !ctx.session.selectChoice(0))
  throw new Error("session model facade is not wired");
await ctx.session.say("Hello", {speaker: "Yuki", voice: "Assets/Voice/001.ogg"});
if (!calls.includes("say:Hello:Yuki::Assets/Voice/001.ogg:"))
  throw new Error("script say facade is not wired");
// Awaited UI and Story flow (B1, B2, B7, B9).
if (await ctx.ui.prompt<string>("inventory") !== "knife" || !ctx.ui.resolve() || !ctx.ui.resolve("lamp", "inventory") ||
    !ctx.ui.isOpen("inventory") || ctx.ui.isOpen("map") || !ctx.ui.closeModal("inventory") ||
    !ctx.ui.closeModal({preset: "fade"}) || ctx.ui.promptToken("inventory").route !== "inventory" ||
    await ctx.input.waitFor(["advance", "accept"]) !== "advance" ||
    ctx.input.waitToken("advance").actions !== "advance")
  throw new Error("awaited UI facade is not wired");
if (ctx.audio.playBytes(new Uint8Array(4), {bus: "voice"}).id !== 7 || ctx.audio.voiceLevel() !== 0.25)
  throw new Error("playBytes and voiceLevel are not wired");
if (ctx.assets.path("assets/click.ogg") !== "Content/Extensions/inv/assets/click.ogg")
  throw new Error("ctx.assets.path does not resolve beside the manifest");
if (!ctx.extensions.has("inv") || ctx.extensions.has("map") || ctx.extensions.list().join() !== "inv,cal")
  throw new Error("extensions facade is not wired");
ctx.session.jump("ending");
ctx.session.call("shop");
for (const expected of ["prompt:inventory", "resolve:null:", "resolve:\"lamp\":inventory", "close:inventory:",
  "close::fade", "wait-input:advance,accept", "jump:ending", "call:shop"])
  if (!calls.includes(expected)) throw new Error(`awaited UI facade did not call ${expected}: ${calls.join(" ")}`);
const heardLines: number[] = [];
const stopLines = ctx.session.onLine((line) => heardLines.push(line.sequence));
for (const handler of eventHandlers.get("dialogue.line") ?? [])
  await handler({sequence: 18, speaker: "", text: "a", voice: "", isChoice: false, sourceId: "s", operationId: "o"});
stopLines();
for (const handler of eventHandlers.get("dialogue.line") ?? [])
  await handler({sequence: 19, speaker: "", text: "b", voice: "", isChoice: false, sourceId: "s", operationId: "o"});
if (heardLines.join(",") !== "18") throw new Error(`session.onLine is not wired: ${heardLines.join(",")}`);
if (ctx.backlog.entries()[0]?.sequence !== 17 || !ctx.backlog.replayVoice(17) ||
    !ctx.backlog.rollback(17))
  throw new Error("backlog model facade is not wired");
if (ctx.settings.get().language !== "zh-TW" || !ctx.settings.set("textScale", 1.25))
  throw new Error("settings model facade is not wired");
const observedDialogue: string[] = [];
const stopObservingDialogue = ctx.session.observeDialogue(
  (model) => observedDialogue.push(model.displayText),
);
dialogueText = "Hello";
for (const handler of eventHandlers.get("frame.update") ?? []) await handler({delta: 0.016});
for (const handler of eventHandlers.get("frame.update") ?? []) await handler({delta: 0.016});
stopObservingDialogue();
dialogueText = "ignored";
for (const handler of eventHandlers.get("frame.update") ?? []) await handler({delta: 0.016});
if (observedDialogue.join("|") !== "Hel|Hello")
  throw new Error(`observable dialogue model is not change-filtered: ${observedDialogue.join("|")}`);
ctx.audio.playBGM("Assets/BGM/theme.ogg");
ctx.audio.playVoice("Assets/Voice/001.ogg");
ctx.audio.stopVoice();
ctx.audio.setBGMVolume(80);
const audio = ctx.audio.play("Assets/Voice/001.ogg", {bus: "voice"});
if (audio.id !== 11 || audio.status() !== "playing" ||
    audio.token().kind !== "audio" || !audio.pause() || !audio.resume() ||
    !audio.seek(0)) throw new Error("audio handle is not wired");
if (!ctx.saves.save(3) || !ctx.saves.load(3) || ctx.saves.query(3).chapter !== "chapter-1") throw new Error("save facade is not wired");
const video = ctx.video.play("Assets/Video/op.mp4", {volume: 0.8, skippable: true});
if (video.id !== 11 || video.status() !== "completed" || video.token().kind !== "video") throw new Error("video handle is not wired");
await video;
ctx.stage.background("Assets/BG/classroom.webp");
if (ctx.stage.backgroundWipe("Assets/BG/night.webp", "Assets/Rules/clouds.webp", {durationSeconds: 0.7, softness: 0.2}) !== 5)
  throw new Error("background wipe is not wired");
ctx.stage.clearCharacters(false);
ctx.stage.layer("mist", "Assets/FX/mist.webp", {scaleX: 1.2, scaleY: 0.8, rotation: 12});
if (!ctx.stage.group("weather") || !ctx.stage.parent("mist", "weather") ||
    !ctx.stage.transform("weather", {x: 4, opacity: 0.8}) ||
    !ctx.stage.order("mist", -1, 2) || !ctx.stage.visible("mist", true) ||
    !ctx.stage.nodeEffect("mist", "dream-node", 0.5, {amount: 0.8}) ||
    !ctx.stage.particles("rain", "rain", {
      seed: 7, maxParticles: 128, texture: "Assets/FX/drop.png",
      spawnShape: "line", position: {x: [0, 1], y: 0},
      velocity: {x: [-10, 10], y: [300, 500]}, lifetime: [1, 2],
      scaleOverLifetime: [{time: 0, value: 1}, {time: 1, value: 0.5}],
      burst: 32, loop: true, duration: 2,
    }))
  throw new Error("stage graph/particle facade is not wired");
ctx.stage.camera({x: 4, y: -2, zoom: 1.1});
ctx.stage.cameraTo({zoom: 1.3, blur: 0.5, duration: 400});
if (ctx.stage.cameraMove("push-in", {target: "kei"}) !== 1.2) throw new Error("camera move facade is not wired");
ctx.stage.depth("$bg", 3);
if (ctx.stage.cameraView().zoom !== 1) throw new Error("camera view facade is not wired");
ctx.stage.screenEffect("fade", 0.3);
ctx.stage.customEffect("dream-tone", 0.65, {amount: 0.8, tint: [1, 0.5, 0, 1]});
if (!ctx.stage.animate("yuki", {x: 100, duration: 250, ease: "outQuad"})) throw new Error("stage animation facade is not wired");
if (!ctx.stage.animate("yuki", {rotation: 8, duration: 1000, loop: -1, yoyo: true})) throw new Error("looping stage animation is not wired");
const animation = ctx.animation.play(ctx.animation.load("Animations/yuki.pxanim"));
if (!ctx.animation.pause(animation) || !ctx.animation.resume(animation) ||
    !ctx.animation.seek(animation, 0.25) || ctx.animation.status(animation) !== "playing" ||
    !ctx.animation.finish(animation)) throw new Error("animation facade is not wired");
if (ctx.animation.token(7).kind !== "animation" || ctx.time.token(0.5).kind !== "timer") throw new Error("await token types are not wired");
if (!defineScreenTransition("tile", ({outgoing, incoming, progress, viewport}) => ({
  operator: "tiles", columns: 8, rows: 5, outgoing, incoming, progress, viewport,
}), engine)) throw new Error("screen transition factory is not wired");
const screenEffect = ctx.effects.play("tile", 0.8);
if (screenEffect !== 9 || ctx.effects.status(screenEffect) !== "completed" || ctx.effects.token(screenEffect).kind !== "screen-effect") throw new Error("screen effect lifecycle is not wired");
await ctx.effects.wait(screenEffect);
await ctx.time.wait(0.25);
await ctx.events.emit("sample", {nested: {count: 2}, values: [true, "ok"]});
if (ctx.input.mouseX() !== 12 || ctx.input.mouseY() !== 24 || !ctx.input.leftClick() || ctx.input.rightClick()) throw new Error("input facade is not wired");
if (!ctx.input.actionPressed("advance") || ctx.input.actionDown("pause")) throw new Error("logical input facade is not wired");
const event = ctx.input.events()[0];
if (!event || event.action !== "sample.interact" || !ctx.input.consume(event.id) ||
    !ctx.input.suppressDefault(event.id) || !ctx.input.registerAction("sample.interact") ||
    !ctx.input.assignContext("sample.interact", "game") ||
    !ctx.input.pushContext("game") ||
    ctx.input.contexts()[1] !== "game" || !ctx.input.popContext() ||
    !ctx.input.bindKey("sample.interact", 44) ||
    ctx.input.keyBindings("sample.interact")[0] !== 44 ||
    ctx.input.wheelBinding("sample.interact")?.threshold !== 1.5 ||
    !ctx.input.setWheelBinding("sample.interact", "down", 1) ||
    ctx.input.keyCode("F1") !== 58 || ctx.input.keyName(58) !== "F1" ||
    ctx.input.rebindKey("sample.interact", "F1").status !== "applied" ||
    ctx.input.addKeyBinding("sample.interact", "F2").status !== "applied" ||
    !ctx.input.removeKeyBinding("sample.interact", "F2") ||
    !ctx.input.beginKeyCapture() || !ctx.input.keyCaptureActive() ||
    ctx.input.takeCapturedKey() !== 58)
  throw new Error("input event facade is not wired");
ctx.input.cancelKeyCapture();
ctx.state.registerProvider("sample", 1, {
  capture: () => ({value: 1}),
  restore: () => undefined,
});
if (ctx.renderer.logicalSize().w !== 1280) throw new Error("renderer logical size is not wired");
if (!ctx.renderer.upsert("portrait.mouth", {kind: "image", phase: "after-stage",
    path: "Assets/Character/yuki.png", bounds: {x: 1, y: 2, w: 30, h: 20},
    source: {x: 0, y: 64, w: 64, h: 32}, clip: {x: 0, y: 0, w: 100, h: 100}}))
  throw new Error("retained render node facade is not wired");
if (!ctx.renderer.remove("portrait.mouth")) throw new Error("retained render removal is not wired");
ctx.renderer.drawAuto("Assets/CG/test.webp", ctx.displayMode.Fit);
ctx.renderer.drawRect({x: 0, y: 0, w: 10, h: 10}, {r: 1, g: 2, b: 3, a: 4});
ctx.renderer.drawRoundedRect({x: 0, y: 0, w: 10, h: 10}, 4, {r: 1, g: 2, b: 3, a: 4});
ctx.renderer.drawText("hello", 1, 2, "Resources/Fonts/NotoSansTC-Bold.ttf", 20, {r: 255, g: 255, b: 255, a: 255});
if (ctx.renderer.measureText("hello", "Resources/Fonts/NotoSansTC-Bold.ttf", 20).h !== 20) throw new Error("renderer text measurement is not wired");

const expected = [
  "var:affection:profile",
  "push:settings",
  "route-effect:title:hud",
  "ui-data:ext.map.title",
  "advance",
  "choice:0",
  "say:Hello:Yuki::Assets/Voice/001.ogg:",
  "prompt:inventory",
  "resolve:null:",
  'resolve:"lamp":inventory',
  "close:inventory:",
  "close::fade",
  "wait-input:advance,accept",
  "bytes:4:voice",
  "jump:ending",
  "call:shop",
  "replay:17",
  "rollback:17",
  "setting:textScale:1.25",
  "bgm:Assets/BGM/theme.ogg",
  "voice:Assets/Voice/001.ogg",
  "voice-stop",
  "bgm-volume:80",
  "save:3",
  "video:Assets/Video/op.mp4",
  "video-wait:11",
  "bg:Assets/BG/classroom.webp",
  "wipe:0.7:0.2",
  "clearCharacters:false",
  "layer:1.2:0.8:12",
  "camera:4:-2:1.1",
  "camera-to:1.3:0.5",
  "camera-move:push-in",
  "depth:$bg:3",
  "stage-effect:fade:0.3",
  'custom-effect:dream-tone:0.65:{"amount":0.8,"tint":[1,0.5,0,1]}',
  "register-effect:tile:tiles",
  "wait:0.25",
  'emit:{"nested":{"count":2},"values":[true,"ok"]}',
  "auto:10",
  "text:Resources/Fonts/NotoSansTC-Bold.ttf:20",
].join("|");
if (calls.join("|") !== expected) throw new Error(`unexpected facade calls: ${calls.join("|")}`);

defineCommand<{amount: number}, number>("test.command", ({amount}) => amount * 2, engine);
defineAction<{enabled: boolean}>("test.action", ({enabled}, context) => {
  if (!enabled || !context.preview) throw new Error("typed action context was lost");
}, engine);

if (commandHandler?.({amount: 4}) !== 8) throw new Error("defineCommand did not register the handler");
await actionHandler?.({enabled: true}, {preview: true});
