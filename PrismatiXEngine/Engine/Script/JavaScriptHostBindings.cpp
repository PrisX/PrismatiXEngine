#include "Engine/Script/JavaScriptHostInternal.h"

// The engine object, the sandbox and cancellation installed in every realm.

namespace px::script {

void ScriptHost::Impl::BindEngine() {
    JSValue global = JS_GetGlobalObject(context);
    JSValue rawObject = JS_NewObject(context);
    for (const auto& [op, method] : kRawMethods)
        JS_SetPropertyStr(context, rawObject, method,
                          JS_NewCFunctionMagic(context, &RawMethod, method, 1,
                                               JS_CFUNC_generic_magic, static_cast<int>(op)));
    JS_SetPropertyStr(context, global, "EngineRaw", rawObject);
    JSValue nativeObject = JS_NewObject(context);
    for (const auto& [op, method] : kNativeMethods)
        JS_SetPropertyStr(context, nativeObject, method,
                          JS_NewCFunctionMagic(context, &NativeMethod, method, 1,
                                               JS_CFUNC_generic_magic, static_cast<int>(op)));
    JS_SetPropertyStr(context, global, "EngineNative", nativeObject);
    JSValue engine = JS_NewObject(context);
    JS_SetPropertyStr(context, engine, "log",
                      JS_NewCFunction(context, &Log, "log", 1));
    JS_SetPropertyStr(context, engine, "RegisterCommand",
                      JS_NewCFunction(context, &RegisterCommand, "RegisterCommand", 2));
    JS_SetPropertyStr(context, engine, "FilterLines",
                      JS_NewCFunction(context, &FilterLines, "FilterLines", 1));
    JS_SetPropertyStr(context, engine, "RegisterAction",
                      JS_NewCFunction(context, &RegisterAction, "RegisterAction", 2));
    JS_SetPropertyStr(
        context, engine, "RegisterStateProvider",
        JS_NewCFunction(context, &RegisterStateProvider,
                        "RegisterStateProvider", 3));
    JS_SetPropertyStr(context, engine, "On",
                      JS_NewCFunction(context, &On, "On", 2));
    JS_SetPropertyStr(context, engine, "Emit",
                      JS_NewCFunction(context, &EmitEvent, "Emit", 2));
    JS_SetPropertyStr(context, engine, "on",
                      JS_NewCFunction(context, &On, "on", 2));
    JS_SetPropertyStr(context, engine, "emit",
                      JS_NewCFunction(context, &EmitEvent, "emit", 2));
    JS_SetPropertyStr(context, engine, "off",
                      JS_NewCFunction(context, &Off, "off", 1));
    JS_SetPropertyStr(context, engine, "listenerCount",
                      JS_NewCFunction(context, &ListenerCountOf,
                                      "listenerCount", 1));
    JS_SetPropertyStr(context, engine, "__runtimeCall",
                      JS_NewCFunction(context, &RuntimeCall, "__runtimeCall", 1));
    JS_SetPropertyStr(context, global, "Engine", engine);

    JSValue console = JS_NewObject(context);
    JS_SetPropertyStr(context, console, "log",
                      JS_NewCFunction(context, &Log, "log", 1));
    JS_SetPropertyStr(context, console, "warn",
                      JS_NewCFunction(context, &Warn, "warn", 1));
    JS_SetPropertyStr(context, console, "error",
                      JS_NewCFunction(context, &ErrorLog, "error", 1));
    JS_SetPropertyStr(context, global, "console", console);
    JS_FreeValue(context, global);

    constexpr std::string_view sandbox = R"js(
            const runtimeCall = Engine.__runtimeCall;
            const bindRuntime = (operation) => (...args) => runtimeCall(operation, ...args);
            Object.defineProperties(Engine, {
                GetVariable: { value: bindRuntime("variables.get") },
                SetVariable: { value: bindRuntime("variables.set") },
                ResourceExists: { value: bindRuntime("resource.exists") },
                ReadResourceText: { value: bindRuntime("resource.readText") },
                ReadResourceBytes: { value: bindRuntime("resource.readBytes") },
                Random: { value: bindRuntime("random.next") },
                PushRoute: { value: bindRuntime("route.push") },
                ReplaceRoute: { value: bindRuntime("route.replace") },
                BackRoute: { value: bindRuntime("route.back") },
                ShowModal: { value: bindRuntime("route.showModal") },
                CloseModal: { value: bindRuntime("route.closeModal") },
                IsRouteOpen: { value: bindRuntime("route.isOpen") },
                ShowPrompt: { value: bindRuntime("wait.prompt") },
                AwaitPrompt: { value: bindRuntime("await.prompt") },
                ResolvePrompt: { value: bindRuntime("route.resolve") },
                WaitInput: { value: bindRuntime("wait.input") },
                Fetch: { value: bindRuntime("wait.net") },
                AwaitInput: { value: bindRuntime("await.input") },
                ExtensionFolder: { value: bindRuntime("extension.folder") },
                PlayAudioBytes: { value: bindRuntime("audio.playBytes") },
                GetVoiceLevel: { value: bindRuntime("audio.voiceLevel") },
                HasExtension: { value: bindRuntime("extensions.has") },
                ListExtensions: { value: bindRuntime("extensions.list") },
                JumpStory: { value: bindRuntime("session.jump") },
                CallStory: { value: bindRuntime("session.call") },
                SetUiData: { value: bindRuntime("ui.setData") },
                GetUiData: { value: bindRuntime("ui.getData") },
                ShowNotice: { value: bindRuntime("ui.notify") },
                DefineOverlay: { value: bindRuntime("ui.defineOverlay") },
                SetRouteTransition: { value: bindRuntime("route.defaultTransition") },
                HasSeen: { value: bindRuntime("profile.hasSeen") },
                MarkSeen: { value: bindRuntime("profile.markSeen") },
                GetProfileData: { value: bindRuntime("profile.getData") },
                SetProfileData: { value: bindRuntime("profile.setData") },
                ClearCount: { value: bindRuntime("profile.clearCount") },
                CGUnlocked: { value: bindRuntime("profile.cgUnlocked") },
                SceneUnlocked: { value: bindRuntime("profile.sceneUnlocked") },
                UnlockCG: { value: bindRuntime("profile.unlockCG") },
                UnlockScene: { value: bindRuntime("profile.unlockScene") },
                GetDialogue: { value: bindRuntime("model.dialogue") },
                GetChoices: { value: bindRuntime("model.choices") },
                AdvanceDialogue: { value: bindRuntime("session.advance") },
                Say: { value: (text, speaker, character, voice, textId) => {
                    runtimeCall("session.presentSay", text, speaker, character, voice, textId);
                    return runtimeCall("wait.dialogue");
                } },
                SelectChoice: { value: bindRuntime("session.selectChoice") },
                GetBacklog: { value: bindRuntime("model.backlog") },
                ReplayBacklogVoice: { value: bindRuntime("backlog.replayVoice") },
                RollbackBacklog: { value: bindRuntime("backlog.rollback") },
                GetSettings: { value: bindRuntime("model.settings") },
                SetSetting: { value: bindRuntime("settings.set") },
                PlaySE: { value: bindRuntime("audio.playSE") },
                PlayVoice: { value: bindRuntime("audio.playVoice") },
                StopVoice: { value: bindRuntime("audio.stopVoice") },
                PlayBGM: { value: bindRuntime("audio.playBGM") },
                StopBGM: { value: bindRuntime("audio.stopBGM") },
                SetBGMVolume: { value: bindRuntime("audio.bgmVolume") },
                SetSEVolume: { value: bindRuntime("audio.seVolume") },
                SetVoiceVolume: { value: bindRuntime("audio.voiceVolume") },
                SetAmbienceVolume: { value: bindRuntime("audio.ambienceVolume") },
                PlayAmbience: { value: bindRuntime("audio.playAmbience") },
                StopAmbience: { value: bindRuntime("audio.stopAmbience") },
                PlayAudio: { value: bindRuntime("audio.play") },
                PauseAudio: { value: bindRuntime("audio.pause") },
                ResumeAudio: { value: bindRuntime("audio.resume") },
                StopAudio: { value: bindRuntime("audio.stop") },
                SeekAudio: { value: bindRuntime("audio.seek") },
                GetAudioStatus: { value: bindRuntime("audio.status") },
                GetAudioPlayback: { value: bindRuntime("audio.state") },
                Save: { value: bindRuntime("save.write") },
                Load: { value: bindRuntime("save.load") },
                Autosave: { value: bindRuntime("save.autosave") },
                DeleteSave: { value: bindRuntime("save.delete") },
                QuerySave: { value: bindRuntime("save.query") },
                ListSaves: { value: bindRuntime("save.list") },
                PlayVideo: { value: bindRuntime("video.play") },
                PauseVideo: { value: bindRuntime("video.pause") },
                ResumeVideo: { value: bindRuntime("video.resume") },
                StopVideo: { value: bindRuntime("video.stop") },
                SkipVideo: { value: bindRuntime("video.skip") },
                GetVideoStatus: { value: bindRuntime("video.status") },
                GetVideoError: { value: bindRuntime("video.error") },
                SetBackground: { value: bindRuntime("stage.background") },
                SetBackgroundWipe: { value: bindRuntime("stage.backgroundWipe") },
                SetCharacter: { value: bindRuntime("stage.character") },
                ClearCharacter: { value: bindRuntime("stage.clearCharacter") },
                ClearCharacters: { value: bindRuntime("stage.clearCharacters") },
                MoveCharacter: { value: bindRuntime("stage.moveCharacter") },
                SetLayer: { value: bindRuntime("stage.layer") },
                SetLayerTransform: { value: bindRuntime("stage.layerTransform") },
                ClearLayer: { value: bindRuntime("stage.clearLayer") },
                SetStageGroup: { value: bindRuntime("stage.group") },
                SetStageNodeParent: { value: bindRuntime("stage.nodeParent") },
                SetStageNodeTransform: { value: bindRuntime("stage.nodeTransform") },
                SetStageNodeOrder: { value: bindRuntime("stage.nodeOrder") },
                SetStageNodeVisibility: { value: bindRuntime("stage.nodeVisibility") },
                SetStageNodeEffect: { value: bindRuntime("stage.nodeEffect") },
                ClearStageNodeEffect: { value: bindRuntime("stage.clearNodeEffect") },
                RemoveStageNode: { value: bindRuntime("stage.removeNode") },
                SetParticleEmitter: { value: bindRuntime("stage.particles") },
                ClearParticleEmitter: { value: bindRuntime("stage.clearParticles") },
                Shake: { value: bindRuntime("stage.shake") },
                SetCamera: { value: bindRuntime("stage.camera") },
                MoveCamera: { value: bindRuntime("stage.cameraTo") },
                PlayCameraMove: { value: bindRuntime("stage.cameraMove") },
                SetDepth: { value: bindRuntime("stage.depth") },
                GetCamera: { value: bindRuntime("stage.cameraView") },
                SetScreenEffect: { value: bindRuntime("stage.screenEffect") },
                ClearScreenEffect: { value: bindRuntime("stage.clearScreenEffect") },
                SetCustomEffect: { value: bindRuntime("stage.customEffect") },
                ClearCustomEffect: { value: bindRuntime("stage.clearCustomEffect") },
                Animate: { value: bindRuntime("stage.animate") },
                LoadAnimation: { value: bindRuntime("animation.load") },
                PlayAnimation: { value: bindRuntime("animation.play") },
                CancelAnimation: { value: bindRuntime("animation.cancel") },
                PauseAnimation: { value: bindRuntime("animation.pause") },
                ResumeAnimation: { value: bindRuntime("animation.resume") },
                SeekAnimation: { value: bindRuntime("animation.seek") },
                FinishAnimation: { value: bindRuntime("animation.finish") },
                GetAnimationStatus: { value: bindRuntime("animation.status") },
                GetAnimationError: { value: bindRuntime("animation.error") },
                RegisterScreenEffect: { value: bindRuntime("effect.register") },
                PlayScreenEffect: { value: bindRuntime("effect.play") },
                StopScreenEffect: { value: bindRuntime("effect.stop") },
                CancelScreenEffect: { value: bindRuntime("effect.cancel") },
                IsScreenEffectPlaying: { value: bindRuntime("effect.playing") },
                GetScreenEffectStatus: { value: bindRuntime("effect.status") },
                AwaitSeconds: { value: bindRuntime("await.timer") },
                AwaitAnimation: { value: bindRuntime("await.animation") },
                AwaitScreenEffect: { value: bindRuntime("await.screenEffect") },
                AwaitVideo: { value: bindRuntime("await.video") },
                AwaitAudio: { value: bindRuntime("await.audio") },
                WaitSeconds: { value: bindRuntime("wait.timer") },
                WaitAnimation: { value: bindRuntime("wait.animation") },
                WaitScreenEffect: { value: bindRuntime("wait.screenEffect") },
                WaitVideo: { value: bindRuntime("wait.video") },
                WaitAudio: { value: bindRuntime("wait.audio") },
                DebugPoint: { value: bindRuntime("debug.point") },
                GetMouseX: { value: bindRuntime("input.mouseX") },
                GetMouseY: { value: bindRuntime("input.mouseY") },
                GetLeftClick: { value: bindRuntime("input.leftClick") },
                GetRightClick: { value: bindRuntime("input.rightClick") },
                GetPlatform: { value: bindRuntime("platform.info") },
                IsInputActionPressed: { value: bindRuntime("input.actionPressed") },
                IsInputActionDown: { value: bindRuntime("input.actionDown") },
                GetInputEvents: { value: bindRuntime("input.events") },
                ConsumeInputEvent: { value: bindRuntime("input.consume") },
                SuppressInputDefault: { value: bindRuntime("input.suppressDefault") },
                RegisterInputAction: { value: bindRuntime("input.registerAction") },
                SetInputActionContext: { value: bindRuntime("input.setActionContext") },
                PushInputContext: { value: bindRuntime("input.pushContext") },
                PopInputContext: { value: bindRuntime("input.popContext") },
                GetInputContexts: { value: bindRuntime("input.contexts") },
                BindInputKey: { value: bindRuntime("input.bindKey") },
                GetInputKeyBindings: { value: bindRuntime("input.keyBindings") },
                GetInputWheelBinding: { value: bindRuntime("input.wheelBinding") },
                SetInputWheelBinding: { value: bindRuntime("input.setWheelBinding") },
                GetInputKeyCode: { value: bindRuntime("input.keyCode") },
                GetInputKeyName: { value: bindRuntime("input.keyName") },
                RebindInputKey: { value: bindRuntime("input.rebindKey") },
                AddInputKeyBinding: { value: bindRuntime("input.addKeyBinding") },
                RemoveInputKeyBinding: { value: bindRuntime("input.removeKeyBinding") },
                BeginInputKeyCapture: { value: bindRuntime("input.beginKeyCapture") },
                IsInputKeyCaptureActive: { value: bindRuntime("input.keyCaptureActive") },
                TakeCapturedInputKey: { value: bindRuntime("input.takeCapturedKey") },
                CancelInputKeyCapture: { value: bindRuntime("input.cancelKeyCapture") },
                IsNamedInputActionPressed: { value: bindRuntime("input.namedActionPressed") },
                IsNamedInputActionDown: { value: bindRuntime("input.namedActionDown") },
                GetLogicalSize: { value: bindRuntime("renderer.logicalSize") },
                UpsertRenderNode: { value: bindRuntime("renderer.upsert") },
                RemoveRenderNode: { value: bindRuntime("renderer.remove") },
                ClearRenderNodes: { value: bindRuntime("renderer.clear") },
                DrawImage: { value: bindRuntime("renderer.drawImage") },
                DrawAuto: { value: bindRuntime("renderer.drawAuto") },
                DrawRect: { value: bindRuntime("renderer.drawRect") },
                DrawRoundedRect: { value: bindRuntime("renderer.drawRoundedRect") },
                DrawText: { value: bindRuntime("renderer.drawText") },
                MeasureText: { value: bindRuntime("renderer.measureText") }
            });
            delete Engine.__runtimeCall;
            globalThis.px = Engine;
            globalThis.DisplayMode = Object.freeze({
                TopLeft: 0, TopRight: 1, BottomLeft: 2, BottomRight: 3,
                Top: 4, Bottom: 5, Left: 6, Right: 7, Center: 8,
                FitWidthBottom: 9, Fit: 10, Fill: 11
            });
            globalThis.Date = undefined;
            globalThis.eval = undefined;
            globalThis.Function = undefined;
            Object.defineProperty(Math, "random", {
                value() { throw new Error("Math.random is disabled; use ctx.random (saved with the game)"); },
                writable: false,
                configurable: false
            });
            Object.freeze(Engine);
            Object.freeze(EngineRaw);
            Object.freeze(EngineNative);
            Object.freeze(console);
        )js";
    BeginExecution();
    JSValue result = JS_Eval(context, sandbox.data(), sandbox.size(),
                             "<prismatix-sandbox>", JS_EVAL_TYPE_GLOBAL);
    EndExecution();
    if (JS_IsException(result)) Error("<prismatix-sandbox>", Exception());
    JS_FreeValue(context, result);
    BindCancellation();
}

void ScriptHost::Impl::BindCancellation() {
    constexpr std::string_view source = R"js((() => {
            const freeze = Object.freeze;
            class AbortError extends Error {
                constructor(kind, label) {
                    super(`${label} was cancelled (${kind})`);
                    this.code = "PXJS7301";
                    this.kind = kind;
                }
            }
            Object.defineProperty(AbortError.prototype, "name", { value: "AbortError" });
            const create = () => {
                let aborted = false;
                let reason;
                let onabort = null;
                const listeners = [];
                const signal = {
                    get aborted() { return aborted; },
                    get reason() { return reason; },
                    get onabort() { return onabort; },
                    set onabort(value) { onabort = typeof value === "function" ? value : null; },
                    addEventListener(type, listener) {
                        if (type !== "abort" || typeof listener !== "function" || aborted) return;
                        if (!listeners.includes(listener)) listeners.push(listener);
                    },
                    removeEventListener(type, listener) {
                        const index = listeners.indexOf(listener);
                        if (type === "abort" && index >= 0) listeners.splice(index, 1);
                    },
                    onAbort(listener) {
                        if (typeof listener !== "function")
                            throw new TypeError("onAbort requires a function");
                        if (aborted) {
                            listener.call(signal, reason);
                            return () => {};
                        }
                        const wrapped = () => listener.call(signal, reason);
                        listeners.push(wrapped);
                        return () => {
                            const index = listeners.indexOf(wrapped);
                            if (index >= 0) listeners.splice(index, 1);
                        };
                    },
                    throwIfAborted() { if (aborted) throw reason; },
                };
                const abort = (error) => {
                    if (aborted) return undefined;
                    aborted = true;
                    reason = error;
                    const event = freeze({ type: "abort", target: signal });
                    let failure;
                    const run = (listener) => {
                        try { listener.call(signal, event); }
                        catch (thrown) { if (failure === undefined) failure = thrown; }
                    };
                    if (onabort) run(onabort);
                    for (const listener of listeners.splice(0)) run(listener);
                    return failure;
                };
                return [freeze(signal), abort];
            };
            return freeze([create, (kind, label) => new AbortError(kind, label)]);
        })())js";
    BeginExecution();
    JSValue factories = JS_Eval(context, source.data(), source.size(),
                                "<prismatix-sandbox>", JS_EVAL_TYPE_GLOBAL);
    EndExecution();
    if (JS_IsException(factories)) {
        Error("<prismatix-sandbox>", Exception());
        return;
    }
    createCancellation = JS_GetPropertyUint32(context, factories, 0);
    makeAbortError = JS_GetPropertyUint32(context, factories, 1);
    JS_FreeValue(context, factories);
}

std::pair<JSValue, JSValue> ScriptHost::Impl::CreateCancellation() {
    if (!JS_IsFunction(context, createCancellation))
        return {JS_UNDEFINED, JS_UNDEFINED};
    BeginExecution();
    JSValue pair = JS_Call(context, createCancellation, JS_UNDEFINED, 0, nullptr);
    EndExecution();
    if (JS_IsException(pair)) {
        Error("<prismatix-sandbox>", Exception());
        return {JS_UNDEFINED, JS_UNDEFINED};
    }
    JSValue signal = JS_GetPropertyUint32(context, pair, 0);
    JSValue abort = JS_GetPropertyUint32(context, pair, 1);
    JS_FreeValue(context, pair);
    return {signal, abort};
}

JSValue ScriptHost::Impl::AbortErrorValue(
    const CancellationReason reason, const std::string& label) {
    const auto kind = CancellationKind(reason);
    if (JS_IsFunction(context, makeAbortError)) {
        JSValue arguments[] = {
            JS_NewStringLen(context, kind.data(), kind.size()),
            JS_NewStringLen(context, label.data(), label.size())};
        BeginExecution();
        JSValue error = JS_Call(context, makeAbortError, JS_UNDEFINED, 2, arguments);
        EndExecution();
        JS_FreeValue(context, arguments[0]);
        JS_FreeValue(context, arguments[1]);
        if (!JS_IsException(error)) return error;
        JS_FreeValue(context, JS_GetException(context));
    }
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "name", JS_NewString(context, "AbortError"));
    JS_SetPropertyStr(context, error, "code", JS_NewString(context, "PXJS7301"));
    JS_SetPropertyStr(context, error, "kind",
                      JS_NewStringLen(context, kind.data(), kind.size()));
    return error;
}

}  // namespace px::script
