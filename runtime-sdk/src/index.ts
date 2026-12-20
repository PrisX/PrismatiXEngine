/** @since 0.1 */
export type RuntimePrimitive = null | boolean | number | string;
/** @since 0.1 */
export type RuntimeValue = RuntimePrimitive | RuntimeValue[] | {[key: string]: RuntimeValue};

/** @since 0.1 */
export interface ResourceRef {
  readonly id?: string;
  readonly uuid?: string;
  readonly path: string;
}

/** @since 0.1 */
export type VariableScope = "session" | "profile";

/**
 * Why a running handler was cancelled (`AbortError.kind`).
 * @since 0.1
 */
export type CancellationKind =
  /** The engine cancelled the Action without a narrower reason. */
  | "cancelled"
  /** The Action was started again and its manifest says `reentry: "restart"`. */
  | "restart"
  /** The UI scene (route) that started the Action was replaced or closed. */
  | "closed"
  /** Skip passed over the Story command while it held the Story. */
  | "skip"
  /** Rollback replaced the running handlers. */
  | "rollback"
  /** A save (or a Preview checkpoint) was loaded over the running handlers. */
  | "load"
  /** The host restarted (Preview restart). */
  | "reset"
  /** The extension was loaded again. */
  | "reload"
  /** The game is shutting down. */
  | "shutdown";

/**
 * What a cancelled handler's signal is aborted with, and what its pending engine wait rejects with.
 * @since 0.1
 */
export interface AbortError extends Error {
  readonly name: "AbortError";
  readonly code: "PXJS7301";
  readonly kind: CancellationKind;
}

/** @since 0.1 */
export interface CancellationEvent {
  readonly type: "abort";
  readonly target: CancellationSignal;
}

/**
 * An AbortSignal-like token passed to every command and Action handler as
 * `context.abortSignal`. When the handler is cancelled the signal aborts
 * (`onabort`, then listeners in the order they were added, all synchronously),
 * the engine wait it awaits rejects with `reason` (a generator gets `reason`
 * thrown at its `yield`), and any engine wait it starts afterwards throws
 * `reason` too, so `catch`/`finally` blocks run before the Player moves on.
 * A handler that finishes on its own never sees its signal abort.
 * @since 0.1
 */
export interface CancellationSignal {
  readonly aborted: boolean;
  /** The AbortError, once aborted. */
  readonly reason: AbortError | undefined;
  onabort: ((this: CancellationSignal, event: CancellationEvent) => void) | null;
  /** Like AbortSignal: a listener added after the abort is never called. */
  addEventListener(type: "abort", listener: (this: CancellationSignal, event: CancellationEvent) => void): void;
  removeEventListener(type: "abort", listener: (this: CancellationSignal, event: CancellationEvent) => void): void;
  /** Calls `listener` on abort (at once if already aborted); the result removes it. */
  onAbort(listener: (reason: AbortError) => void): Unsubscribe;
  /** Throws `reason` when aborted. */
  throwIfAborted(): void;
}

/**
 * True for the AbortError a cancelled handler sees (rethrow it, or let `finally` run).
 * @since 0.1
 */
export function isAbortError(value: unknown): value is AbortError {
  return typeof value === "object" && value !== null &&
    (value as {name?: unknown}).name === "AbortError";
}

/**
 * What the Player passes as the second argument of every command handler.
 * @since 0.1
 */
export interface ScriptCommandContext {
  /** Aborts when the Story command is cancelled (skip, rollback, load, reset, reload, shutdown). */
  readonly abortSignal: CancellationSignal;
}

/**
 * What the Player passes as the second argument of every Action handler.
 * @since 0.1
 */
export interface ScriptActionContext {
  /** True while Studio/Preview runs the Action; avoid irreversible work then. */
  readonly preview: boolean;
  /** The UI scene (route document) whose control fired the Action. */
  readonly scene?: string;
  /** The UUID of the control that fired the Action. */
  readonly node?: string;
  /** The control signal, such as "pressed" or "toggled". */
  readonly signal?: string;
  /** The route that was current when the Action started. */
  readonly route?: string;
  /**
   * Aborts when the Action is cancelled: restarted (reentry "restart"), its
   * scene closed, or the running handlers replaced by a load, rollback,
   * reset, reload or shutdown.
   */
  readonly abortSignal: CancellationSignal;
  readonly [key: string]: RuntimeValue | CancellationSignal | undefined;
}

/**
 * A command or Action may also be a generator that yields Engine await tokens
 * (`yield ctx.time.token(0.5)`). Each yield is a persistent, saveable
 * suspension point, exactly like awaiting the matching `wait` Promise. A
 * prompt or input token's `yield` evaluates to what it resolved with
 * (`const item = yield ctx.ui.promptToken("inventory")`); a command's
 * `return` value goes to the Story's `-> name`.
 * @since 0.1
 */
export type EngineWaitGenerator<TReturn = void> = Generator<EngineAwaitToken, TReturn, unknown>;

/**
 * What a command handler returns (or its Promise fulfils with, or its
 * generator returns) is the command's result: written `[cmd ... -> name]`,
 * the Story stores it in `name`, checked against the variable's type.
 * @since 0.1
 */
export type ScriptCommandHandler<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>, TResult = unknown> =
  (args: TArgs, context: ScriptCommandContext) => TResult | Promise<TResult> | EngineWaitGenerator<TResult>;

/** @since 0.1 */
export type ScriptActionHandler<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>> =
  (args: TArgs, context: ScriptActionContext) => void | Promise<void> | EngineWaitGenerator;

/**
 * A `resource` parameter as the Player passes it: catalog identity and path.
 * @since 0.1
 */
export interface ResourceValue {
  readonly id: string;
  readonly path: string;
}

/**
 * A `vec2` parameter.
 * @since 0.1
 */
export interface Vec2Value {
  readonly x: number;
  readonly y: number;
}

/**
 * Typed manifest declarations. `prismatix` generates a declaration file per
 * extension (`prismatix-extension.d.ts`) that augments these interfaces from
 * the `.pxextension` manifest, so `defineCommand("id", handler)` checks the id
 * and types the handler's arguments without hand-written generics:
 *
 * ```ts
 * declare module "@prisx/prismatix-runtime" {
 *   interface ExtensionCommandDeclarations {
 *     "game.raise": {readonly args: {readonly amount: number}; readonly await: false;
 *       readonly rollback: "boundary"};
 *   }
 * }
 * ```
 * @since 0.1
 */
export interface ExtensionCommandDeclarations {}
/** @since 0.1 */
export interface ExtensionActionDeclarations {}
/**
 * Set by the generated declarations: `{readonly id: "..."; readonly declared: true}`.
 * @since 0.1
 */
export interface ExtensionManifestTypes {}

/** @since 0.1 */
export type DeclaredCommandId = keyof ExtensionCommandDeclarations & string;
/** @since 0.1 */
export type DeclaredActionId = keyof ExtensionActionDeclarations & string;

type ManifestTypesLoaded = ExtensionManifestTypes extends {readonly declared: true} ? true : false;

/**
 * With generated manifest types, an id that the manifest does not declare is
 * a type error (the Player would reject its registration at load time).
 * @since 0.1
 */
export type CommandIdForExplicitArgs = ManifestTypesLoaded extends true
  ? DeclaredCommandId | "(this command id is not declared in the extension manifest)" : string;
/** @since 0.1 */
export type ActionIdForExplicitArgs = ManifestTypesLoaded extends true
  ? DeclaredActionId | "(this Action id is not declared in the extension manifest)" : string;

/** @since 0.1 */
export type DeclaredCommandArgs<K extends DeclaredCommandId> =
  ExtensionCommandDeclarations[K] extends {readonly args: infer A} ? A : Record<string, RuntimeValue>;
/** @since 0.1 */
export type DeclaredActionArgs<K extends DeclaredActionId> =
  ExtensionActionDeclarations[K] extends {readonly args: infer A} ? A : Record<string, RuntimeValue>;

/**
 * The manifest's `result` type of a declared command (unknown without one).
 * @since 0.1
 */
export type DeclaredCommandResult<K extends DeclaredCommandId> =
  ExtensionCommandDeclarations[K] extends {readonly result: infer R} ? R : unknown;

/** @since 0.1 */
export type DeclaredCommandHandler<K extends DeclaredCommandId, TResult = DeclaredCommandResult<K>> =
  (args: DeclaredCommandArgs<K>, context: ScriptCommandContext) =>
    TResult | void | Promise<TResult | void> | EngineWaitGenerator<TResult | void>;
/** @since 0.1 */
export type DeclaredActionHandler<K extends DeclaredActionId> =
  (args: DeclaredActionArgs<K>, context: ScriptActionContext) => void | Promise<void> | EngineWaitGenerator;

/** @since 0.1 */
export interface LogicalSize {
  readonly w: number;
  readonly h: number;
}

/** @since 0.1 */
export interface Rect {
  readonly x: number;
  readonly y: number;
  readonly w: number;
  readonly h: number;
}

/** @since 0.1 */
export interface Color {
  readonly r: number;
  readonly g: number;
  readonly b: number;
  readonly a: number;
}

/** @since 0.1 */
export interface StageTweenSpec {
  readonly x?: number;
  readonly y?: number;
  readonly scale?: number;
  readonly alpha?: number;
  /** Degrees, for characters and image layers. */
  readonly rotation?: number;
  readonly duration?: number;
  readonly ease?: string;
  /** Passes to play; -1 repeats until replaced. Saved with the Stage. */
  readonly loop?: number;
  /** Every other pass runs back to the start. */
  readonly yoyo?: boolean;
}

/**
 * The 2.5D camera ([camera] in Story). Each value eases on its own over
 * `duration` milliseconds (0: at once); under reduced motion the camera lands
 * at once (focus and blur still ease).
 * @since 0.1
 */
export interface StageCameraOptions {
  readonly x?: number;
  readonly y?: number;
  readonly zoom?: number;
  /** Degrees, clockwise, from -360 to 360. */
  readonly rotate?: number;
  /** The depth that is sharp, from -0.9 to 50 (0 is the characters' plane). */
  readonly focus?: number;
  /** Depth of field, 0 (off) to 1. */
  readonly blur?: number;
  /** Handheld sway, 0 (still) to 1. */
  readonly sway?: number;
  readonly duration?: number;
  readonly ease?: string;
}

/** The named camera moves of `[camera]`. @since 0.1 */
export type StageCameraMove = "push-in" | "pull-back" | "pan-left" | "pan-right" | "pan-up" | "pan-down" |
  "rack-focus" | "sway" | "still" | "reset";

/**
 * The camera now, and every depth set: `$bg` is the background, a character
 * by name, an image layer by name, `$particles.front` / `$particles.back` the
 * weather.
 * @since 0.1
 */
export interface StageCameraView {
  readonly x: number;
  readonly y: number;
  readonly zoom: number;
  readonly rotate: number;
  readonly focus: number;
  readonly blur: number;
  readonly sway: number;
  readonly moving: boolean;
  readonly depths: Readonly<Record<string, number>>;
}

/** @since 0.1 */
export interface RouteTransitionOptions {
  readonly preset?: string;
  /** Seconds. A zero duration settles on the incoming screen immediately. */
  readonly durationSeconds?: number;
}

/** The Story's `[bg path transition=wipe rule=r]`: the background changes at
 * once and a whole-screen rule wipe reveals it. 
 * @since 0.1
 */
export interface BackgroundWipeOptions {
  /** Seconds, 0 or more. Default 0.5. */
  readonly durationSeconds?: number;
  /** The soft edge, 0..1 of the rule's range. Default 0.25. */
  readonly softness?: number;
  /** Light parts of the rule change first. */
  readonly reverse?: boolean;
}

/** @since 0.1 */
export interface LayerTransformOptions {
  readonly x?: number;
  readonly y?: number;
  readonly scaleX?: number;
  readonly scaleY?: number;
  readonly rotation?: number;
  readonly alpha?: number;
  readonly z?: number;
}

/** @since 0.1 */
export interface StageNodeTransform {
  readonly x?: number;
  readonly y?: number;
  readonly scaleX?: number;
  readonly scaleY?: number;
  /** Degrees, composed through the parent hierarchy. */
  readonly rotation?: number;
  /** Local opacity in the inclusive range 0..1. */
  readonly opacity?: number;
}

/** @since 0.1 */
export type ParticlePreset = "rain" | "snow" | "sakura" | "dust" | "light" | "motes";
/** @since 0.1 */
export type ParticleRange = number | readonly [minimum: number, maximum: number];
/** @since 0.1 */
export interface ParticleCurvePoint {
  readonly time: number;
  readonly value: number;
}
/** @since 0.1 */
export interface ParticleColorCurvePoint {
  readonly time: number;
  readonly value: readonly [r: number, g: number, b: number, a: number];
}
/** @since 0.1 */
export interface ParticleVectorRanges {
  readonly x?: ParticleRange;
  readonly y?: ParticleRange;
}

/** @since 0.1 */
export interface ParticleEmitterOptions {
  /** Reproducible stream id; all random sampling remains engine-owned. */
  readonly seed?: number;
  readonly rate?: number;
  readonly maxParticles?: number;
  readonly z?: number;
  readonly opacity?: number;
  readonly wind?: number;
  readonly speed?: number;
  readonly size?: number;
  readonly texture?: string;
  readonly atlas?: {
    readonly columns?: number;
    readonly rows?: number;
    readonly firstFrame?: number;
    readonly frameCount?: number;
  };
  readonly spawnShape?: "point" | "box" | "line" | "ellipse";
  /** Normalized logical Stage coordinates. */
  readonly position?: ParticleVectorRanges;
  /** Logical pixels per second. */
  readonly velocity?: ParticleVectorRanges;
  /** Logical pixels per second squared. */
  readonly acceleration?: ParticleVectorRanges;
  readonly lifetime?: ParticleRange;
  readonly rotation?: ParticleRange;
  readonly angularVelocity?: ParticleRange;
  readonly scale?: ParticleRange;
  readonly initialOpacity?: ParticleRange;
  readonly scaleOverLifetime?: readonly ParticleCurvePoint[];
  readonly opacityOverLifetime?: readonly ParticleCurvePoint[];
  readonly colorOverLifetime?: readonly ParticleColorCurvePoint[];
  readonly gravity?: number;
  readonly variation?: number;
  readonly burst?: number;
  readonly loop?: boolean;
  readonly duration?: number;
}

/** @since 0.1 */
export type StageScreenEffect = "flash" | "fade" | "blur" | "vignette" | "color-grade";
/** @since 0.1 */
export type CustomEffectParameterValue =
  number | readonly [number, number] |
  readonly [number, number, number, number];
/** @since 0.1 */
export type CustomEffectNamedParameters =
  Readonly<Record<string, CustomEffectParameterValue>>;
/**
 * Positional slots remain supported for compatibility with pre-schema scripts.
 * @since 0.1
 */
export type CustomEffectParameters = CustomEffectNamedParameters |
  readonly (readonly number[])[];
/** @since 0.1 */
export type ScreenEffectStatus = "unknown" | "playing" | "completed" | "stopped" | "cancelled";

/** @since 0.1 */
export interface ScreenTextureReference {
  readonly kind: "screen-texture";
  readonly slot: "outgoing" | "incoming";
}

/** @since 0.1 */
export interface EffectProgressReference {
  readonly kind: "effect-parameter";
  readonly name: "progress";
}

/** @since 0.1 */
export interface EffectViewportReference {
  readonly kind: "effect-parameter";
  readonly name: "viewport";
}

/** @since 0.1 */
export interface ScreenEffectContext {
  readonly outgoing: ScreenTextureReference;
  readonly incoming: ScreenTextureReference;
  readonly progress: EffectProgressReference;
  readonly viewport: EffectViewportReference;
}

/** @since 0.1 */
export type ScreenEffectOperator =
  | "none" | "fade" | "crossfade" | "slide-left" | "slide-right" | "tiles";

/** @since 0.1 */
export interface ScreenEffectPlan {
  readonly operator: ScreenEffectOperator;
  /** Native tile compositor parameters; ignored by non-tile operators. */
  readonly columns?: number;
  readonly rows?: number;
  readonly stagger?: number;
  readonly order?: "row-major" | "column-major" | "reverse";
  /** Symbolic inputs keep the plan portable; they are resolved by native code. */
  readonly outgoing?: ScreenTextureReference;
  readonly incoming?: ScreenTextureReference;
  readonly progress?: EffectProgressReference;
  readonly viewport?: EffectViewportReference;
}

/** @since 0.1 */
export type ScreenEffectFactory = (context: ScreenEffectContext) => ScreenEffectPlan;

/** @since 0.1 */
export interface TimerAwaitToken {
  readonly kind: "timer";
  readonly seconds: number;
}

/** @since 0.1 */
export interface AnimationAwaitToken {
  readonly kind: "animation";
  readonly handle: number;
}

/** @since 0.1 */
export interface ScreenEffectAwaitToken {
  readonly kind: "screen-effect";
  readonly handle: number;
}

/** @since 0.1 */
export interface VideoAwaitToken {
  readonly kind: "video";
  readonly handle: number;
}

/** @since 0.1 */
export interface AudioAwaitToken {
  readonly kind: "audio";
  readonly handle: number;
}

/** @since 0.1 */
export type AudioBus = "music" | "sound-effect" | "voice" | "ambience";
/** @since 0.1 */
export type AudioStatus =
  | "invalid" | "playing" | "paused" | "completed" | "stopped" | "failed";
/** @since 0.1 */
export type AudioPhase = "single" | "intro" | "loop";

/** @since 0.1 */
export interface AudioPlayOptions {
  readonly bus?: AudioBus;
  readonly loop?: boolean;
  readonly fadeMilliseconds?: number;
  /** Plays path once, then loops this resource while retaining the handle. */
  readonly loopPath?: string;
}

/** @since 0.1 */
export interface AudioPlaybackModel {
  readonly id: number;
  readonly bus: AudioBus;
  readonly status: AudioStatus;
  readonly phase: AudioPhase;
  readonly path: string;
  readonly introPath: string;
  readonly loopPath: string;
  readonly playbackFrame: number;
  readonly loop: boolean;
}

/**
 * Awaiting this object suspends only at the native audio wait boundary.
 * @since 0.1
 */
export interface AudioHandle extends PromiseLike<void> {
  readonly id: number;
  pause(): boolean;
  resume(): boolean;
  stop(fadeMilliseconds?: number): boolean;
  seek(playbackFrame: number): boolean;
  status(): AudioStatus;
  playback(): AudioPlaybackModel | null;
  wait(): Promise<void>;
  token(): AudioAwaitToken;
}

/** @since 0.1 */
export type VideoStatus = "unknown" | "playing" | "paused" | "completed" | "stopped" | "failed" | "unavailable";

/** @since 0.1 */
export interface VideoPlayOptions {
  readonly volume?: number;
  readonly skippable?: boolean;
}

/**
 * Awaiting this object suspends only at the native video wait boundary.
 * @since 0.1
 */
export interface VideoHandle extends PromiseLike<void> {
  readonly id: number;
  pause(): boolean;
  resume(): boolean;
  stop(): boolean;
  skip(): boolean;
  status(): VideoStatus;
  error(): string;
  wait(): Promise<void>;
  token(): VideoAwaitToken;
}

/** @since 0.1 */
export interface SaveSlotInfo {
  readonly slot: number;
  readonly exists: boolean;
  readonly chapter: string;
  readonly timestamp: number;
  readonly hasThumbnail: boolean;
}

/**
 * Read-only dialogue state for authored HUDs and non-standard presentations.
 * @since 0.1
 */
export interface DialogueModel {
  readonly active: boolean;
  readonly speaker: string;
  readonly fullText: string;
  readonly displayText: string;
  readonly voice: string;
  readonly currentChar: number;
  readonly totalChars: number;
  /** Normalized typewriter progress in the inclusive range 0..1. */
  readonly progress: number;
  readonly finished: boolean;
  readonly textColor: Color;
  readonly outlineColor: Color;
  readonly effect: string;
  readonly effectProgress: number;
}

/** @since 0.1 */
export interface SayOptions {
  readonly speaker?: string;
  readonly character?: string;
  readonly voice?: string;
  readonly textId?: string;
}

/** @since 0.1 */
export interface ChoiceModel {
  readonly index: number;
  readonly text: string;
  readonly target: string;
  /** The label the option goes to as written in the Story (`school` for `- 學校 -> school`); "" without one. */
  readonly label: string;
  readonly sourceId: string;
  readonly operationId: string;
  /** Story `else disabled`: shown greyed out; selectChoice refuses it. */
  readonly disabled: boolean;
  /** Why it is greyed out ("" without a reason). */
  readonly reason: string;
  /** A timed choice ([choice duration=5s]) is counting down. */
  readonly timed: boolean;
  /** Milliseconds the timed choice has left, and its whole duration (0 untimed). */
  readonly timeLeftMs: number;
  readonly timeTotalMs: number;
}

/** @since 0.1 */
export interface BacklogEntryModel {
  /** Stable append identity; unlike an array index it survives front eviction. */
  readonly sequence: number;
  readonly speaker: string;
  readonly text: string;
  readonly voice: string;
  readonly isChoice: boolean;
  readonly sourceId: string;
  readonly operationId: string;
}

/**
 * Built-in settings remain defaults; unknown keys may be supplied by a host.
 * @since 0.1
 */
export interface SettingsModel {
  readonly bgmVolume: number;
  readonly seVolume: number;
  readonly voiceVolume: number;
  readonly textSpeedMs: number;
  readonly autoWaitMs: number;
  readonly skipReadOnly: boolean;
  readonly fullscreen: boolean;
  readonly windowWidth: number;
  readonly windowHeight: number;
  readonly language: string;
  readonly textScale: number;
  readonly highContrast: boolean;
  readonly reducedMotion: boolean;
  readonly selfVoicing: boolean;
  /** Timed Story choices count down; off, they wait like any other. */
  readonly timedChoices: boolean;
  readonly supportedLocales: readonly string[];
  readonly custom?: Readonly<Record<string, RuntimeValue>>;
}

/** @since 0.1 */
export type ModelSubscriber<T> = (snapshot: T) => void;
/** @since 0.1 */
export type Unsubscribe = () => void;

/** @since 0.1 */
export type JsonValue =
  | null
  | boolean
  | number
  | string
  | JsonValue[]
  | { readonly [key: string]: JsonValue };

/** @since 0.1 */
export interface ExtensionStateProvider<T extends JsonValue = JsonValue> {
  capture(): T;
  restore(state: T): void;
  migrate?(state: JsonValue, fromVersion: number, toVersion: number): T;
}

/** @since 0.1 */
export type LogicalInputAction =
  | "navigate-up" | "navigate-down" | "navigate-left" | "navigate-right"
  | "accept" | "cancel" | "focus-next" | "focus-previous"
  | "advance" | "menu" | "backlog" | "toggle-auto" | "toggle-skip"
  | "toggle-ui" | "quick-save" | "quick-load" | "rollback" | "pause";

/** @since 0.1 */
export type InputActionId = LogicalInputAction | (string & {});
/** @since 0.1 */
export interface KeyRebindResult {
  readonly status: "applied" | "unknown-action" | "invalid-scancode" | "missing-binding" | "conflict" | "limit-reached";
  readonly conflicts: readonly string[];
}
/** @since 0.1 */
export type InputEventType =
  | "pointer-down" | "pointer-up" | "pointer-move" | "pointer-wheel"
  | "text" | "action";
/** @since 0.1 */
export type PointerButton = "none" | "primary" | "secondary" | "middle";
/** @since 0.1 */
export interface PlatformInfo {
  readonly os: "windows" | "macos" | "linux" | "android" | "ios" | "web";
  /** True on phones and tablets, where the game always fills the screen. */
  readonly mobile: boolean;
}

/** @since 0.1 */
export interface InputEvent {
  readonly id: number;
  readonly frame: number;
  readonly type: InputEventType;
  readonly pointerId: number;
  readonly button: PointerButton;
  readonly x: number;
  readonly y: number;
  readonly deltaX: number;
  readonly deltaY: number;
  readonly text: string;
  readonly action: string;
}

/**
 * When a node or mesh is drawn. `stage-back` (over the background) and
 * `stage-front` (over the characters) are inside the Stage: in its
 * coordinates, moved by `[camera]` and `[shake]`, under its effects
 * (`@experimental`). The others are outside it, in screen coordinates.
 * @since 0.1
 */
export type RenderPhase =
  | "before-stage" | "after-stage" | "before-ui" | "after-ui" | "stage-back" | "stage-front";

/** @since 0.1 */
export interface RenderTransform {
  readonly translateX?: number;
  readonly translateY?: number;
  readonly scaleX?: number;
  readonly scaleY?: number;
  readonly rotation?: number;
  readonly pivotX?: number;
  readonly pivotY?: number;
}

/** @since 0.1 */
export interface RenderNodeBase extends RenderTransform {
  readonly phase?: RenderPhase;
  readonly order?: number;
  readonly visible?: boolean;
  /** Empty or omitted means every route. */
  readonly route?: string;
  readonly bounds: Rect;
  readonly clip?: Rect;
  readonly color?: Color;
}

/** @since 0.1 */
export type RenderNode =
  | (RenderNodeBase & {
      readonly kind: "image";
      readonly path: string;
      /** Source pixels in the image; omitted draws the complete resource. */
      readonly source?: Rect;
    })
  | (RenderNodeBase & {readonly kind: "rect"})
  | (RenderNodeBase & {readonly kind: "rounded-rect"; readonly radius: number})
  | (RenderNodeBase & {
      readonly kind: "text";
      readonly text: string;
      readonly font: string;
      readonly fontSize: number;
    });

/**
 * `ctx.ui.promptToken(route)`: shows `route` and waits until an Action
 * resolves it; the `yield` gives the value (null when it closed otherwise).
 * @experimental
 * @since 0.1
 */
export interface PromptAwaitToken {
  readonly kind: "prompt";
  readonly route: string;
}

/**
 * `ctx.input.waitToken(actions)`: the next press of one of the actions
 * (comma-separated); the `yield` gives the action pressed.
 * @experimental
 * @since 0.1
 */
export interface InputAwaitToken {
  readonly kind: "input";
  readonly actions: string;
}

/** @since 0.1 */
export type EngineAwaitToken = TimerAwaitToken | AnimationAwaitToken | ScreenEffectAwaitToken | VideoAwaitToken |
  AudioAwaitToken | PromptAwaitToken | InputAwaitToken;

/** @since 0.1 */
export type AnimationStatus =
  | "unknown" | "playing" | "paused" | "completed" | "cancelled" | "failed";

/** @since 0.1 */
export interface TimelineMarkerEvent {
  readonly handle: number;
  readonly playbackClip: string;
  readonly clip: string;
  readonly clipName: string;
  readonly marker: string;
  readonly markerId: string;
  readonly loopIteration: number;
  readonly playbackLoopIteration: number;
  readonly payload: RuntimeValue;
}

/**
 * Events the Player emits to every extension. Payload values that came from
 * native code are strings (`slot`, `delta`); scripts may emit any other name
 * with any JSON payload through `emit`.
 * @since 0.1
 */
export interface EngineEventMap {
  /** Once, after the extensions have loaded and the game starts. */
  "engine.ready": null;
  /** Once, while the Player shuts down. Do no engine work here. */
  "engine.shutdown": null;
  /** Every frame before pending commands/Actions advance. `delta` is seconds. */
  "frame.update": {readonly delta: string};
  /** A Story scenario started; `resource` is its Runtime IR path. */
  "scenario.started": {readonly resource: string};
  "save.loaded": {readonly slot: string};
  "save.written": {readonly slot: string};
  /**
   * The extensions' saved state (`ctx.state`) was replaced: a save was
   * loaded (`load`, after `save.loaded`), the player rolled back
   * (`rollback`) or a new game started from the state the entries left
   * (`start`). Publish screen data again from `ctx.state` here.
   */
  "state.restored": {readonly reason: "load" | "rollback" | "start"};
  /** A Timeline marker crossed during playback. */
  "timeline.marker": TimelineMarkerEvent;
  /**
   * The player clicked a Story `[link=target]` in the message. `kind` is
   * `tips`, `action`, `web` (an http(s) address) or `name` (anything else,
   * for an extension to handle); `value` is the target without its `kind:`.
   */
  "text.link": {readonly target: string; readonly kind: string; readonly value: string};
  /**
   * One event per line the backlog gains (a Story line, a choice taken, an
   * extension's `say`), oldest first, delivered before the next
   * `frame.update`: every line, even several in one frame (skip). A load,
   * rollback or new game starts again from the restored backlog without
   * repeating its lines. `ctx.session.onLine` wraps it.
   * @experimental
   */
  "dialogue.line": BacklogEntryModel;
}

/** @since 0.1 */
export type EngineEventName = keyof EngineEventMap;
/** @since 0.1 */
export type EngineEventHandler<K extends EngineEventName> =
  (payload: EngineEventMap[K]) => void | Promise<void>;

/** @since 0.1 */
export interface StateOptions<T extends JsonValue> {
  /** Raise when the saved shape changes and supply `migrate`. Default 1. */
  readonly version?: number;
  readonly initial: T;
  migrate?(state: JsonValue, fromVersion: number, toVersion: number): T;
}

/** @since 0.1 */
export interface StateStore<T extends JsonValue> {
  get(): T;
  set(value: T): void;
  update(change: (current: T) => T): T;
  /** Restores `initial`. */
  reset(): void;
}

/**
 * The sandbox `console`: these three methods write to the Player log.
 * @since 0.1
 */
export interface SandboxConsole {
  log(...values: unknown[]): void;
  warn(...values: unknown[]): void;
  error(...values: unknown[]): void;
}

/** @since 0.1 */
export interface DisplayModeTable {
  readonly TopLeft: 0;
  readonly TopRight: 1;
  readonly BottomLeft: 2;
  readonly BottomRight: 3;
  readonly Top: 4;
  readonly Bottom: 5;
  readonly Left: 6;
  readonly Right: 7;
  readonly Center: 8;
  readonly FitWidthBottom: 9;
  readonly Fit: 10;
  readonly Fill: 11;
}

/** @since 0.1 */
export type DisplayMode = DisplayModeTable[keyof DisplayModeTable];

/**
 * A Story line as a line filter sees it (`ctx.session.filterLines`). @experimental
 * @since 0.1
 */
export interface LineFilterInput {
  /** As it will be shown: translated, `{…}` filled in, inline markup and text tags kept. */
  readonly text: string;
  /** The speaking character's id; empty for narration. */
  readonly character: string;
  /** The line's stable ID (its translation key); may be empty. */
  readonly textId: string;
  /** The language the line is shown in. */
  readonly locale: string;
  /**
   * What the text is: a Story `line`, a `choice` option, a greyed-out
   * option's `reason`, a `caption` or a `notice`. Every kind is kept by
   * saves and rollback and filtered again on a language switch.
   */
  readonly kind: "line" | "choice" | "reason" | "caption" | "notice";
}

/**
 * Returns the text to show, or `undefined` to leave the line as it is. @experimental
 * @since 0.1
 */
export type LineFilter = (line: LineFilterInput) => string | undefined;

/** @since 0.1 */
export interface PrismatiXEngine {
  log(...values: unknown[]): void;
  RegisterCommand<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>, TResult = unknown>(id: string, handler: ScriptCommandHandler<TArgs, TResult>): void;
  /** This realm's line filter (`null` removes it); needs `runtime`. @experimental */
  FilterLines(filter: LineFilter | null): void;
  RegisterAction<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>>(id: string, handler: ScriptActionHandler<TArgs>): void;
  /** Subscribes; the result is the listener id that `off` takes. */
  on<K extends EngineEventName>(event: K, handler: EngineEventHandler<K>): number;
  on(event: string, handler: (payload: RuntimeValue) => void | Promise<void>): number;
  /** Removes the listener `on` returned; false when it was already gone. */
  off(listener: number): boolean;
  /** Live listeners of this extension for `event` (all events when omitted). */
  listenerCount(event?: string): number;
  emit(event: string, payload?: RuntimeValue): Promise<void>;
  /** @deprecated Use on. */
  On(event: string, handler: (payload: RuntimeValue) => void | Promise<void>): number;
  /** @deprecated Use emit. */
  Emit(event: string, payload?: RuntimeValue): Promise<void>;

  GetVariable(name: string): RuntimeValue | undefined;
  SetVariable(name: string, value: RuntimeValue, scope?: VariableScope): void;

  ResourceExists(path: string): boolean;
  ReadResourceText(path: string): string;
  /** A packaged file's bytes (at most 64 MiB). */
  ReadResourceBytes(path: string): Uint8Array;
  /** The extension's saved generator: a number in [0, 1). */
  Random(): number;

  PushRoute(route: string, transition?: RouteTransitionOptions): boolean;
  ReplaceRoute(route: string, transition?: RouteTransitionOptions): boolean;
  BackRoute(transition?: RouteTransitionOptions): boolean;
  ShowModal(route: string, transition?: RouteTransitionOptions): boolean;
  /** Closes the top modal, or the modal `route` wherever it is (false when it is not open). */
  CloseModal(transition?: RouteTransitionOptions, route?: string): boolean;
  /** Is `route` on the route stack or among the open modals? */
  IsRouteOpen(route: string): boolean;
  /** Shows `route` as a modal (unless open) and waits until it is resolved or closed. */
  ShowPrompt(route: string, transition?: RouteTransitionOptions): Promise<RuntimeValue>;
  AwaitPrompt(route: string, transition?: RouteTransitionOptions): PromptAwaitToken;
  /** Resolves the prompt on `route` (the top modal when omitted) with `value` and closes it. */
  ResolvePrompt(value?: RuntimeValue, route?: string): boolean;
  /** The next press of one of `actions` (input action names). */
  WaitInput(actions: string | readonly string[]): Promise<string>;
  /**
   * ctx.net.fetch without the json() helper. Needs "net" and the URL's
   * origin in the manifest's net.origins.
   * @experimental
   */
  Fetch(url: string, options?: NetFetchOptions): Promise<NetResponseData>;
  AwaitInput(actions: string | readonly string[]): InputAwaitToken;
  /** The project folder of this extension's manifest ("" at the project root). */
  ExtensionFolder(): string;
  /** Is the extension `id` loaded in this game? */
  HasExtension(id: string): boolean;
  /** The ids of the extensions this game loaded, in load order. */
  ListExtensions(): readonly string[];
  /** From a Story command with rollback "boundary": where the Story goes when it ends. */
  JumpStory(label: string): void;
  CallStory(label: string): void;
  /** Writes screen data under "ext." (needs "ui"); false where no screens are shown. */
  SetUiData(path: string, value: RuntimeValue): boolean;
  GetUiData(path: string): RuntimeValue | null;
  /** A short notice where the HUD shows chapter titles (needs "ui"); false without a HUD. */
  ShowNotice(text: string, seconds?: number): boolean;
  /** Declares a story overlay route (needs "ui"); false in a host without them. */
  DefineOverlay(route: string): boolean;
  SetRouteTransition(outgoing: string, incoming: string, transition: RouteTransitionOptions): boolean;

  HasSeen(id: string): boolean;
  MarkSeen(id: string): void;
  /** This extension's player-global value `id` in the profile (null when none or no profile). Needs "persistence". */
  GetProfileData(id: string): RuntimeValue | null;
  /** Keeps a JSON value in the profile under this extension (null removes it); false in a host without a profile. */
  SetProfileData(id: string, value: RuntimeValue): boolean;
  ClearCount(): number;
  CGUnlocked(id: string): boolean;
  SceneUnlocked(id: string): boolean;
  UnlockCG(id: string): void;
  UnlockScene(id: string): void;

  GetDialogue(): DialogueModel;
  GetChoices(): readonly ChoiceModel[];
  AdvanceDialogue(): boolean;
  Say(text: string, speaker?: string, character?: string, voice?: string, textId?: string): Promise<void>;
  SelectChoice(index: number): boolean;
  GetBacklog(): readonly BacklogEntryModel[];
  ReplayBacklogVoice(sequence: number): boolean;
  RollbackBacklog(sequence: number): boolean;
  GetSettings(): SettingsModel;
  SetSetting(name: string, value: RuntimeValue): boolean;

  PlaySE(path: string): void;
  PlayVoice(path: string): void;
  StopVoice(): void;
  PlayBGM(path: string, loop?: boolean, fadeMilliseconds?: number): void;
  StopBGM(fadeMilliseconds?: number): void;
  SetBGMVolume(volume: number): void;
  SetSEVolume(volume: number): void;
  SetVoiceVolume(volume: number): void;
  SetAmbienceVolume(volume: number): void;
  PlayAmbience(path: string, loop?: boolean, fadeMilliseconds?: number): void;
  StopAmbience(fadeMilliseconds?: number): void;
  PlayAudio(path: string, bus?: AudioBus, loop?: boolean, fadeMilliseconds?: number, loopPath?: string): number;
  /** Plays a sound file held as bytes on the sound-effect or voice bus. */
  PlayAudioBytes(bytes: Uint8Array, bus?: "sound-effect" | "voice", loop?: boolean): number;
  /** The playing voice line's loudness, 0..1 (0 when none plays). */
  GetVoiceLevel(): number;
  PauseAudio(handle: number): boolean;
  ResumeAudio(handle: number): boolean;
  StopAudio(handle: number, fadeMilliseconds?: number): boolean;
  SeekAudio(handle: number, playbackFrame: number): boolean;
  GetAudioStatus(handle: number): AudioStatus;
  GetAudioPlayback(handle: number): AudioPlaybackModel | null;

  Save(slot: number): boolean;
  Load(slot: number): boolean;
  Autosave(): boolean;
  DeleteSave(slot: number): boolean;
  QuerySave(slot: number): SaveSlotInfo;
  ListSaves(count?: number): readonly SaveSlotInfo[];

  PlayVideo(path: string, volume?: number, skippable?: boolean): number;
  PauseVideo(handle: number): boolean;
  ResumeVideo(handle: number): boolean;
  StopVideo(handle: number): boolean;
  SkipVideo(handle: number): boolean;
  GetVideoStatus(handle: number): VideoStatus;
  GetVideoError(handle: number): string;

  SetBackground(path: string, transition?: boolean): void;
  /** Returns the screen transition's handle; 0 when skipping or loading lands on the end state at once. */
  SetBackgroundWipe(path: string, rulePath: string, durationSeconds?: number, softness?: number, reverse?: boolean): number;
  SetCharacter(name: string, image: string, slot?: number, transition?: boolean, x?: number, y?: number, scale?: number): void;
  ClearCharacter(name: string, transition?: boolean): void;
  ClearCharacters(transition?: boolean): void;
  MoveCharacter(name: string, slot: number): void;
  SetLayer(name: string, image: string, x?: number, y?: number, scale?: number, alpha?: number, z?: number): void;
  SetLayerTransform(name: string, image: string, x?: number, y?: number, scaleX?: number, scaleY?: number, rotation?: number, alpha?: number, z?: number): void;
  ClearLayer(name: string): void;
  SetStageGroup(name: string, parent?: string): boolean;
  SetStageNodeParent(name: string, parent: string): boolean;
  SetStageNodeTransform(name: string, transform: StageNodeTransform): boolean;
  SetStageNodeOrder(name: string, z: number, order: number): boolean;
  SetStageNodeVisibility(name: string, visible: boolean): boolean;
  SetStageNodeEffect(name: string, effect: string, progress: number, parameters?: CustomEffectNamedParameters): boolean;
  ClearStageNodeEffect(name: string): void;
  RemoveStageNode(name: string): void;
  SetParticleEmitter(name: string, preset: ParticlePreset, options?: ParticleEmitterOptions): boolean;
  ClearParticleEmitter(name: string): void;
  Shake(milliseconds?: number, amplitude?: number): void;
  SetCamera(x: number, y: number, zoom: number): void;
  MoveCamera(options: StageCameraOptions): void;
  /** The seconds the move takes (0 when it lands at once). */
  PlayCameraMove(move: StageCameraMove, options?: {readonly target?: string; readonly amount?: number;
    readonly duration?: number; readonly ease?: string}): number;
  SetDepth(target: string, depth: number, options?: {readonly duration?: number; readonly ease?: string}): void;
  GetCamera(): StageCameraView;
  SetScreenEffect(effect: StageScreenEffect, amount: number): void;
  ClearScreenEffect(effect: StageScreenEffect): void;
  SetCustomEffect(effect: string, progress: number, parameters?: CustomEffectParameters): void;
  ClearCustomEffect(): void;
  Animate(target: string, properties: StageTweenSpec): boolean;

  LoadAnimation(path: string): string;
  PlayAnimation(resourceId: string, awaitCompletion?: boolean, speed?: number): number;
  CancelAnimation(handle: number): boolean;
  PauseAnimation(handle: number): boolean;
  ResumeAnimation(handle: number): boolean;
  SeekAnimation(handle: number, positionSeconds: number, apply?: boolean): boolean;
  FinishAnimation(handle: number, apply?: boolean): boolean;
  GetAnimationStatus(handle: number): AnimationStatus;
  GetAnimationError(handle: number): string;
  RegisterScreenEffect(id: string, plan: ScreenEffectPlan): boolean;
  PlayScreenEffect(id: string, durationSeconds?: number, parameters?: CustomEffectNamedParameters): number;
  StopScreenEffect(handle: number): boolean;
  CancelScreenEffect(handle: number): boolean;
  IsScreenEffectPlaying(handle: number): boolean;
  GetScreenEffectStatus(handle: number): ScreenEffectStatus;
  AwaitSeconds(seconds: number): TimerAwaitToken;
  AwaitAnimation(handle: number): AnimationAwaitToken;
  AwaitScreenEffect(handle: number): ScreenEffectAwaitToken;
  AwaitVideo(handle: number): VideoAwaitToken;
  AwaitAudio(handle: number): AudioAwaitToken;
  WaitSeconds(seconds: number): Promise<void>;
  WaitAnimation(handle: number): Promise<void>;
  WaitScreenEffect(handle: number): Promise<void>;
  WaitVideo(handle: number): Promise<void>;
  WaitAudio(handle: number): Promise<void>;

  DebugPoint(source: string, line: number, locals?: Record<string, RuntimeValue>, functionName?: string): Promise<void>;

  GetMouseX(): number;
  GetMouseY(): number;
  GetLeftClick(): boolean;
  GetRightClick(): boolean;
  /** The platform the game runs on, fixed for the session. */
  GetPlatform(): PlatformInfo;
  IsInputActionPressed(action: LogicalInputAction): boolean;
  IsInputActionDown(action: LogicalInputAction): boolean;
  GetInputEvents(): readonly InputEvent[];
  ConsumeInputEvent(eventId: number): boolean;
  SuppressInputDefault(eventId: number): boolean;
  RegisterInputAction(action: string): boolean;
  SetInputActionContext(action: string, context: string): boolean;
  PushInputContext(context: string): boolean;
  PopInputContext(): boolean;
  GetInputContexts(): readonly string[];
  BindInputKey(action: string, scancode: number): boolean;
  GetInputKeyBindings(action: string): readonly number[];
  GetInputWheelBinding(action: string): {direction: "up" | "down" | "none"; threshold: number} | null;
  SetInputWheelBinding(action: string, direction: "up" | "down" | "none", threshold?: number): boolean;
  GetInputKeyCode(name: string): number | null;
  GetInputKeyName(scancode: number): string;
  RebindInputKey(action: string, key: string | number, allowConflict?: boolean): KeyRebindResult;
  AddInputKeyBinding(action: string, key: string | number, allowConflict?: boolean): KeyRebindResult;
  RemoveInputKeyBinding(action: string, key: string | number): boolean;
  BeginInputKeyCapture(): boolean;
  IsInputKeyCaptureActive(): boolean;
  TakeCapturedInputKey(): number | null;
  CancelInputKeyCapture(): void;
  IsNamedInputActionPressed(action: string): boolean;
  IsNamedInputActionDown(action: string): boolean;
  RegisterStateProvider<T extends JsonValue>(
    id: string,
    version: number,
    provider: ExtensionStateProvider<T>,
  ): void;

  GetLogicalSize(): LogicalSize;
  UpsertRenderNode(id: string, node: RenderNode): boolean;
  RemoveRenderNode(id: string): boolean;
  ClearRenderNodes(): void;
  DrawImage(path: string, x: number, y: number, width: number, height: number, alpha?: number): void;
  DrawAuto(path: string, displayMode: DisplayMode, alpha?: number): void;
  DrawRect(x: number, y: number, width: number, height: number, r: number, g: number, b: number, a: number): void;
  DrawRoundedRect(x: number, y: number, width: number, height: number, radius: number, r: number, g: number, b: number, a: number): void;
  DrawText(text: string, x: number, y: number, font: string, size: number, r: number, g: number, b: number, a?: number): void;
  MeasureText(text: string, font: string, size: number): LogicalSize;
}

/** @since 0.1 */
export const ENGINE_HOST_BINDINGS = [
  "log",
  "RegisterCommand",
  "FilterLines",
  "RegisterAction",
  "on",
  "off",
  "listenerCount",
  "emit",
  "On",
  "Emit",
  "GetVariable",
  "SetVariable",
  "ResourceExists",
  "ReadResourceText",
  "ReadResourceBytes",
  "Random",
  "PushRoute",
  "ReplaceRoute",
  "BackRoute",
  "ShowModal",
  "CloseModal",
  "IsRouteOpen",
  "ShowPrompt",
  "AwaitPrompt",
  "ResolvePrompt",
  "WaitInput",
  "Fetch",
  "AwaitInput",
  "ExtensionFolder",
  "HasExtension",
  "ListExtensions",
  "JumpStory",
  "CallStory",
  "SetUiData",
  "GetUiData",
  "ShowNotice",
  "DefineOverlay",
  "SetRouteTransition",
  "HasSeen",
  "MarkSeen",
  "GetProfileData",
  "SetProfileData",
  "ClearCount",
  "CGUnlocked",
  "SceneUnlocked",
  "UnlockCG",
  "UnlockScene",
  "GetDialogue",
  "GetChoices",
  "AdvanceDialogue",
  "Say",
  "SelectChoice",
  "GetBacklog",
  "ReplayBacklogVoice",
  "RollbackBacklog",
  "GetSettings",
  "SetSetting",
  "PlaySE",
  "PlayVoice",
  "StopVoice",
  "PlayBGM",
  "StopBGM",
  "SetBGMVolume",
  "SetSEVolume",
  "SetVoiceVolume",
  "SetAmbienceVolume",
  "PlayAmbience",
  "StopAmbience",
  "PlayAudio",
  "PlayAudioBytes",
  "GetVoiceLevel",
  "PauseAudio",
  "ResumeAudio",
  "StopAudio",
  "SeekAudio",
  "GetAudioStatus",
  "GetAudioPlayback",
  "Save",
  "Load",
  "Autosave",
  "DeleteSave",
  "QuerySave",
  "ListSaves",
  "PlayVideo",
  "PauseVideo",
  "ResumeVideo",
  "StopVideo",
  "SkipVideo",
  "GetVideoStatus",
  "GetVideoError",
  "SetBackground",
  "SetBackgroundWipe",
  "SetCharacter",
  "ClearCharacter",
  "ClearCharacters",
  "MoveCharacter",
  "SetLayer",
  "SetLayerTransform",
  "ClearLayer",
  "SetStageGroup",
  "SetStageNodeParent",
  "SetStageNodeTransform",
  "SetStageNodeOrder",
  "SetStageNodeVisibility",
  "SetStageNodeEffect",
  "ClearStageNodeEffect",
  "RemoveStageNode",
  "SetParticleEmitter",
  "ClearParticleEmitter",
  "Shake",
  "SetCamera",
  "MoveCamera",
  "PlayCameraMove",
  "SetDepth",
  "GetCamera",
  "SetScreenEffect",
  "ClearScreenEffect",
  "SetCustomEffect",
  "ClearCustomEffect",
  "Animate",
  "LoadAnimation",
  "PlayAnimation",
  "CancelAnimation",
  "PauseAnimation",
  "ResumeAnimation",
  "SeekAnimation",
  "FinishAnimation",
  "GetAnimationStatus",
  "GetAnimationError",
  "RegisterScreenEffect",
  "PlayScreenEffect",
  "StopScreenEffect",
  "CancelScreenEffect",
  "IsScreenEffectPlaying",
  "GetScreenEffectStatus",
  "AwaitSeconds",
  "AwaitAnimation",
  "AwaitScreenEffect",
  "AwaitVideo",
  "AwaitAudio",
  "WaitSeconds",
  "WaitAnimation",
  "WaitScreenEffect",
  "WaitVideo",
  "WaitAudio",
  "DebugPoint",
  "GetMouseX",
  "GetMouseY",
  "GetLeftClick",
  "GetRightClick",
  "GetPlatform",
  "IsInputActionPressed",
  "IsInputActionDown",
  "GetInputEvents",
  "ConsumeInputEvent",
  "SuppressInputDefault",
  "RegisterInputAction",
  "SetInputActionContext",
  "PushInputContext",
  "PopInputContext",
  "GetInputContexts",
  "BindInputKey",
  "GetInputKeyBindings",
  "GetInputWheelBinding",
  "SetInputWheelBinding",
  "GetInputKeyCode",
  "GetInputKeyName",
  "RebindInputKey",
  "AddInputKeyBinding",
  "RemoveInputKeyBinding",
  "BeginInputKeyCapture",
  "IsInputKeyCaptureActive",
  "TakeCapturedInputKey",
  "CancelInputKeyCapture",
  "IsNamedInputActionPressed",
  "IsNamedInputActionDown",
  "RegisterStateProvider",
  "GetLogicalSize",
  "UpsertRenderNode",
  "RemoveRenderNode",
  "ClearRenderNodes",
  "DrawImage",
  "DrawAuto",
  "DrawRect",
  "DrawRoundedRect",
  "DrawText",
  "MeasureText",
] as const satisfies readonly (keyof PrismatiXEngine)[];

type MissingEngineBinding = Exclude<keyof PrismatiXEngine, (typeof ENGINE_HOST_BINDINGS)[number]>;
const engineBindingCoverage: MissingEngineBinding extends never ? true : never = true;
void engineBindingCoverage;

declare global {
  // These globals are installed by the native/wasm JavaScriptHost before an
  // extension entry script is evaluated. `px` is an alias of `Engine`.
  // The sandbox `console` is declared by "@prisx/prismatix-runtime/sandbox".
  var Engine: PrismatiXEngine;
  var px: PrismatiXEngine;
  var DisplayMode: DisplayModeTable;
}

/** @since 0.1 */
export interface PrismatiXRandom {
  /** A number in [0, 1). */
  next(): number;
  /** An integer from `min` to `max`, both included. */
  int(min: number, max: number): number;
  /** A number in [min, max). */
  range(min: number, max: number): number;
  /** True with probability `probability` (0-1). */
  chance(probability: number): boolean;
  /** One item; undefined for an empty list. */
  pick<T>(items: readonly T[]): T | undefined;
  /** A shuffled copy (Fisher-Yates). */
  shuffle<T>(items: readonly T[]): T[];
}

function createRandom(engine: PrismatiXEngine): PrismatiXRandom {
  const next = () => engine.Random();
  const int = (min: number, max: number) => {
    const low = Math.ceil(Math.min(min, max)), high = Math.floor(Math.max(min, max));
    if (!Number.isFinite(low) || !Number.isFinite(high) || low > high) throw new RangeError("random.int needs a finite range holding an integer");
    return low + Math.floor(next() * (high - low + 1));
  };
  return Object.freeze({
    next,
    int,
    range: (min: number, max: number) => min + next() * (max - min),
    chance: (probability: number) => next() < probability,
    pick: <T>(items: readonly T[]) => items.length === 0 ? undefined : items[Math.floor(next() * items.length)],
    shuffle: <T>(items: readonly T[]) => {
      const copy = [...items];
      for (let index = copy.length - 1; index > 0; index--) {
        const other = Math.floor(next() * (index + 1));
        [copy[index], copy[other]] = [copy[other]!, copy[index]!];
      }
      return copy;
    },
  });
}

/**
 * ctx.net.fetch options. Cookie, Host, Content-Length, Connection and Proxy-* headers cannot be set.
 * @since 0.1
 */
export interface NetFetchOptions {
  readonly method?: "GET" | "POST" | "PUT" | "PATCH" | "DELETE" | "HEAD";
  /** At most 32. */
  readonly headers?: Readonly<Record<string, string>>;
  /** At most 1 MiB; send JSON as JSON.stringify(value) with a Content-Type header. */
  readonly body?: string;
}

/**
 * What ctx.net.fetch's request got back.
 * @since 0.1
 */
export interface NetResponseData {
  /** The HTTP status; 0 when no answer came. */
  readonly status: number;
  /** A 2xx status. */
  readonly ok: boolean;
  /** The answer's body as UTF-8 text. */
  readonly text: string;
  readonly contentType: string;
  /** Why no answer came; "" when one did. */
  readonly error: string;
}

/** @since 0.1 */
export interface NetResponse extends NetResponseData {
  /** The body parsed as JSON (throws SyntaxError when it is not). */
  json(): unknown;
}

/** @since 0.1 */
export interface PrismatiXContext {
  readonly raw: PrismatiXEngine;
  readonly displayMode: DisplayModeTable;
  readonly variables: {
    get(name: string): RuntimeValue | undefined;
    set(name: string, value: RuntimeValue, scope?: VariableScope): void;
  };
  readonly assets: {
    exists(path: string): boolean;
    readText(path: string): string;
    /** A packaged file's bytes (at most 64 MiB; larger throws RangeError PXJS7804). */
    readBytes(path: string): Uint8Array;
    /**
     * A file of this extension as a project path: `path("assets/click.ogg")`
     * is the click.ogg in the assets/ folder beside the manifest, wherever
     * the game installed it. The game ships that folder whole.
     */
    path(relative: string): string;
  };
  /**
   * Random numbers for extensions (Math.random is disabled). The generator
   * belongs to this extension, is seeded by the engine for each new session
   * and is saved with the game: a load or rollback returns it to where it
   * was, so the same draws follow. Draws inside a command or Action are
   * journaled like other engine operations.
   */
  readonly random: PrismatiXRandom;
  readonly ui: {
    push(route: string, transition?: RouteTransitionOptions): boolean;
    replace(route: string, transition?: RouteTransitionOptions): boolean;
    back(transition?: RouteTransitionOptions): boolean;
    showModal(route: string, transition?: RouteTransitionOptions): boolean;
    /**
     * Publishes data the project's screens bind to (`bind={{text: "ext.myFx.title"}}`,
     * `ItemsPlaced items={{path: "ext.myFx.rows", ...}}`). Paths start with
     * `ext.`; the first write defines the path, later writes update every
     * bound control. Presentation only: never saved, so publish again from
     * saved state (`ctx.state`) after a load. Returns false in a host that
     * shows no screens. Needs the "ui" capability.
     */
    setData(path: string, value: RuntimeValue): boolean;
    /** What `setData` last wrote at `path` (null when nothing has). */
    getData(path: string): RuntimeValue | null;
    /**
     * The extension's own UI text (`strings` in its .pxextension, keys
     * `ext.<name>.<key>`) in the player's language: the project's
     * translation (prismatix l10n), else the manifest's text in that
     * language, else in the game's source language; `fallback` (default
     * the key) where no host has it. Read it again when the language
     * changes (`ctx.settings.observe`).
     */
    text(key: string, fallback?: string): string;
    /**
     * A short notice in the HUD, where it shows chapter titles ("New TIPS:
     * 蒼月"), for `seconds` (default 3, at most 60). Presentation only: not
     * saved, not shown again by a replay. False where no HUD shows it.
     * Needs the "ui" capability.
     */
    notify(text: string, options?: {readonly seconds?: number}): boolean;
    /**
     * Declares `route` (a screen the extension brings) a story overlay:
     * shown with `showModal`, it takes the HUD's place while the Story goes
     * on beneath it. Lines keep coming, a click or Enter that no control
     * of the overlay takes advances them, and auto, skip, rollback, the
     * backlog and the menus work as on the HUD; a right click hides it as
     * it hides the HUD. Any other modal screen pauses the Story. Call it
     * while the extension entry runs. The Player and the Preview support
     * it; other hosts answer false. Needs the "ui" capability.
     */
    defineOverlay(route: string): boolean;
    /**
     * Closes the top modal, or with a route the modal `route` wherever it
     * is in the modal stack; false when it is not open.
     */
    closeModal(transition?: RouteTransitionOptions): boolean;
    closeModal(route: string, transition?: RouteTransitionOptions): boolean;
    /** Is `route` shown: on the route stack or among the open modals? @experimental */
    isOpen(route: string): boolean;
    /**
     * Shows `route` (a screen the extension or the game brings) as a modal
     * and waits, holding the command or Action, until an Action resolves it
     * with `ctx.ui.resolve(value)`; resolves with that value, or null when
     * the screen is closed some other way (Back, a stock control). The wait
     * is saved: a load or rollback mid-prompt comes back to the open screen
     * and the same wait, and a resolved value is replayed, never asked
     * again. Skip stops at a prompt, as at a choice. Await it only in a
     * command or Action handler. Needs "ui".
     * @experimental
     */
    prompt<T extends RuntimeValue = RuntimeValue>(route: string, transition?: RouteTransitionOptions): Promise<T | null>;
    /** The generator form of `prompt`: `const value = yield ctx.ui.promptToken(route)`. @experimental */
    promptToken(route: string, transition?: RouteTransitionOptions): PromptAwaitToken;
    /**
     * Ends the prompt on `route` (default: the top modal) with `value`
     * (JSON, default null) and closes its screen. Call it from the Action a
     * control of the prompt's screen runs. False when no handler waits on
     * that route. Needs "ui".
     * @experimental
     */
    resolve(value?: RuntimeValue, route?: string): boolean;
    setTransition(outgoing: string, incoming: string, transition: RouteTransitionOptions): boolean;
  };
  readonly progress: {
    hasSeen(id: string): boolean;
    markSeen(id: string): void;
    clearCount(): number;
    cgUnlocked(id: string): boolean;
    sceneUnlocked(id: string): boolean;
    unlockCG(id: string): void;
    unlockScene(id: string): void;
  };
  readonly session: {
    dialogue(): DialogueModel;
    choices(): readonly ChoiceModel[];
    /** Delivers the current snapshot immediately, then only changed snapshots. */
    observeDialogue(subscriber: ModelSubscriber<DialogueModel>): Unsubscribe;
    /** Delivers the current snapshot immediately, then only changed snapshots. */
    observeChoices(subscriber: ModelSubscriber<readonly ChoiceModel[]>): Unsubscribe;
    advance(): boolean;
    /** One line per anchored Story command; resolves after the player advances. */
    say(text: string, options?: SayOptions): Promise<void>;
    selectChoice(index: number): boolean;
    /**
     * From a Story command handler: when the command ends, the Story jumps
     * to `label` (as `[jump label]`) instead of going on to the next line.
     * The command's manifest must say `"rollback": "boundary"`; the label
     * must be in the Story (a `label` parameter is checked when the Story
     * is built). Once per command run; a load or rollback replays it. A
     * command skip passes still takes a jump it already asked for.
     * @experimental
     */
    jump(label: string): void;
    /** As `jump`, but `[call label]`: the Story comes back after the command at `[return]`. @experimental */
    call(label: string): void;
    /**
     * Calls `handler` once for every line the backlog gains, in order, even
     * several in one frame (the "dialogue.line" event); `sequence` is the
     * backlog's stable identity. Not called again for lines a load or
     * rollback restores. Presentation only: subscribe while the entry runs.
     * @experimental
     */
    onLine(handler: (line: BacklogEntryModel) => void): Unsubscribe;
    /**
     * Rewrites every Story line before the message shows it and the backlog
     * keeps it (a translation or a censor filter). Runs at once, with no
     * engine access: it may read its own state but not change the game, and
     * must give the same text for the same line and state, since a load, a
     * rollback or a language switch shows the line through it again. Return
     * `undefined` to leave a line as it is; keep the line's text tags, which
     * the message animates and the backlog shows still. A filter that
     * throws or takes too long leaves lines unfiltered (`PXJS7120`). One per
     * extension; the returned function removes it.
     * @experimental
     */
    filterLines(filter: LineFilter): Unsubscribe;
  };
  readonly backlog: {
    entries(): readonly BacklogEntryModel[];
    /** Delivers the current snapshot immediately, then only changed snapshots. */
    observe(subscriber: ModelSubscriber<readonly BacklogEntryModel[]>): Unsubscribe;
    replayVoice(sequence: number): boolean;
    rollback(sequence: number): boolean;
  };
  readonly settings: {
    get(): SettingsModel;
    /** Delivers the current snapshot immediately, then only changed snapshots. */
    observe(subscriber: ModelSubscriber<SettingsModel>): Unsubscribe;
    set(name: string, value: RuntimeValue): boolean;
  };
  readonly audio: {
    play(path: string, options?: AudioPlayOptions): AudioHandle;
    from(handle: number): AudioHandle;
    playSE(path: string): void;
    /**
     * Plays a sound held as bytes (a WAV, Ogg, Opus or MP3 file the
     * extension made or read with ctx.assets.readBytes) on the sound-effect
     * or voice bus. Like a sound effect it is never saved.
     * @experimental
     */
    playBytes(bytes: Uint8Array, options?: {readonly bus?: "sound-effect" | "voice"; readonly loop?: boolean}): AudioHandle;
    /**
     * The playing voice line's loudness now, 0..1 (RMS before volume), for
     * lip sync: read it each frame (ctx.frame.onUpdate). 0 when no voice plays.
     */
    voiceLevel(): number;
    playVoice(path: string): void;
    stopVoice(): void;
    playBGM(path: string, options?: {readonly loop?: boolean; readonly fadeMilliseconds?: number}): void;
    stopBGM(fadeMilliseconds?: number): void;
    setBGMVolume(volume: number): void;
    setSEVolume(volume: number): void;
    setVoiceVolume(volume: number): void;
    setAmbienceVolume(volume: number): void;
    playAmbience(path: string, options?: {readonly loop?: boolean; readonly fadeMilliseconds?: number}): void;
    stopAmbience(fadeMilliseconds?: number): void;
  };
  readonly saves: {
    save(slot: number): boolean;
    load(slot: number): boolean;
    autosave(): boolean;
    delete(slot: number): boolean;
    query(slot: number): SaveSlotInfo;
    list(count?: number): readonly SaveSlotInfo[];
  };
  readonly video: {
    play(path: string, options?: VideoPlayOptions): VideoHandle;
    from(handle: number): VideoHandle;
  };
  readonly stage: {
    background(path: string, transition?: boolean): void;
    backgroundWipe(path: string, rulePath: string, options?: BackgroundWipeOptions): number;
    character(name: string, image: string, options?: {readonly slot?: number; readonly transition?: boolean; readonly x?: number; readonly y?: number; readonly scale?: number}): void;
    clearCharacter(name: string, transition?: boolean): void;
    clearCharacters(transition?: boolean): void;
    moveCharacter(name: string, slot: number): void;
    layer(name: string, image: string, options?: LayerTransformOptions & {readonly scale?: number}): void;
    clearLayer(name: string): void;
    group(name: string, parent?: string): boolean;
    parent(name: string, parent: string): boolean;
    transform(name: string, transform: StageNodeTransform): boolean;
    order(name: string, z: number, order: number): boolean;
    visible(name: string, visible: boolean): boolean;
    nodeEffect(name: string, effect: string, progress: number, parameters?: CustomEffectNamedParameters): boolean;
    clearNodeEffect(name: string): void;
    remove(name: string): void;
    particles(name: string, preset: ParticlePreset, options?: ParticleEmitterOptions): boolean;
    clearParticles(name: string): void;
    shake(options?: {readonly milliseconds?: number; readonly amplitude?: number}): void;
    camera(options: {readonly x?: number; readonly y?: number; readonly zoom?: number}): void;
    /** Eases the 2.5D camera: pan, zoom, roll, focus, depth of field and sway. */
    cameraTo(options: StageCameraOptions): void;
    /**
     * Plays a named move; `target` is who push-in moves towards and rack-focus
     * focuses on. Returns the seconds it takes: `await ctx.time.wait(seconds)`.
     */
    cameraMove(move: StageCameraMove, options?: {readonly target?: string; readonly amount?: number;
      readonly duration?: number; readonly ease?: string}): number;
    /**
     * How far from the camera a target stands ([depth]): 0 the characters'
     * plane, positive farther (it moves less when the camera moves), negative
     * nearer; -0.9 to 50.
     */
    depth(target: string, depth: number, options?: {readonly duration?: number; readonly ease?: string}): void;
    cameraView(): StageCameraView;
    screenEffect(effect: StageScreenEffect, amount: number): void;
    clearScreenEffect(effect: StageScreenEffect): void;
    customEffect(effect: string, progress: number, parameters?: CustomEffectParameters): void;
    clearCustomEffect(): void;
    animate(target: string, properties: StageTweenSpec): boolean;
  };
  readonly animation: {
    load(path: string): string;
    play(resourceId: string, options?: {readonly awaitCompletion?: boolean; readonly speed?: number}): number;
    cancel(handle: number): boolean;
    pause(handle: number): boolean;
    resume(handle: number): boolean;
    seek(handle: number, positionSeconds: number, apply?: boolean): boolean;
    finish(handle: number, apply?: boolean): boolean;
    status(handle: number): AnimationStatus;
    error(handle: number): string;
    onMarker(handler: (event: TimelineMarkerEvent) => void | Promise<void>): Unsubscribe;
    wait(handle: number): Promise<void>;
    token(handle: number): AnimationAwaitToken;
  };
  readonly time: {
    wait(seconds: number): Promise<void>;
    token(seconds: number): TimerAwaitToken;
  };
  readonly effects: {
    register(id: string, effect: ScreenEffectPlan | ScreenEffectFactory): boolean;
    play(id: string, durationSeconds?: number, parameters?: CustomEffectNamedParameters): number;
    stop(handle: number): boolean;
    cancel(handle: number): boolean;
    isPlaying(handle: number): boolean;
    status(handle: number): ScreenEffectStatus;
    wait(handle: number): Promise<void>;
    token(handle: number): ScreenEffectAwaitToken;
  };
  readonly events: {
    /**
     * Subscribes until the returned function is called, which removes the
     * listener from the Player (it is never called again, even later in the
     * event that is being delivered). Listeners are runtime state, not saved:
     * subscribe while the extension entry runs, not inside a command/Action.
     */
    on<K extends EngineEventName>(event: K, handler: EngineEventHandler<K>): Unsubscribe;
    on(event: string, handler: (payload: RuntimeValue) => void | Promise<void>): Unsubscribe;
    /** Delivers the next occurrence only, then removes the listener. */
    once<K extends EngineEventName>(event: K, handler: EngineEventHandler<K>): Unsubscribe;
    once(event: string, handler: (payload: RuntimeValue) => void | Promise<void>): Unsubscribe;
    emit(event: string, payload?: RuntimeValue): Promise<void>;
    /** Live listeners of this extension for `event` (all events when omitted). */
    listenerCount(event?: string): number;
  };
  readonly frame: {
    /** Calls `handler` every frame with the elapsed seconds (`frame.update`) until stopped. */
    onUpdate(handler: (deltaSeconds: number) => void): Unsubscribe;
  };
  /** Writes to the Player log (and the Studio/QA console). */
  readonly log: {
    info(...values: unknown[]): void;
    warn(...values: unknown[]): void;
    error(...values: unknown[]): void;
  };
  /** The platform the game runs on: `os` is "windows", "macos", "linux", "android" or "ios". */
  readonly platform: PlatformInfo;
  /**
   * The network, for extensions that declare the "net" capability and list
   * where they may go in the manifest (`"net": {"origins": ["https://api.example.com"]}`;
   * the player sees the list at install). Works in an async command or Action.
   * @experimental
   */
  readonly net: {
    /**
     * Sends one request to an https:// URL on a declared origin (http:// only
     * for localhost and 127.0.0.1). Resolves with the answer; a server that
     * cannot be reached is an answer too (`ok` false, `status` 0, `error`
     * says why), so the promise rejects only for a request the engine will
     * not send. No cookies or system credentials are sent; answers are at
     * most 4 MiB, and 30 s without one is an error. The answer is kept with
     * the game: a load or rollback into the middle of the command resumes
     * with the same answer instead of asking again. Windows and the Web Player
     * (where the server's CORS rules apply) have it; elsewhere, and in
     * previews, `error` says it is not available.
     */
    fetch(url: string, options?: NetFetchOptions): Promise<NetResponse>;
  };
  readonly input: {
    mouseX(): number;
    mouseY(): number;
    leftClick(): boolean;
    rightClick(): boolean;
    actionPressed(action: LogicalInputAction): boolean;
    actionDown(action: LogicalInputAction): boolean;
    events(): readonly InputEvent[];
    consume(eventId: number): boolean;
    suppressDefault(eventId: number): boolean;
    registerAction(action: string): boolean;
    assignContext(action: string, context: string): boolean;
    pushContext(context: string): boolean;
    popContext(): boolean;
    contexts(): readonly string[];
    bindKey(action: string, scancode: number): boolean;
    keyBindings(action: string): readonly number[];
    wheelBinding(action: string): {readonly direction: "up" | "down" | "none"; readonly threshold: number} | null;
    setWheelBinding(action: string, direction: "up" | "down" | "none", threshold?: number): boolean;
    keyCode(name: string): number | null;
    keyName(scancode: number): string;
    rebindKey(action: string, key: string | number, allowConflict?: boolean): KeyRebindResult;
    addKeyBinding(action: string, key: string | number, allowConflict?: boolean): KeyRebindResult;
    removeKeyBinding(action: string, key: string | number): boolean;
    beginKeyCapture(): boolean;
    keyCaptureActive(): boolean;
    takeCapturedKey(): number | null;
    cancelKeyCapture(): void;
    namedActionPressed(action: string): boolean;
    namedActionDown(action: string): boolean;
    /**
     * Waits for the next press of one of `actions` (logical actions such as
     * "advance" or "accept", or named ones) and resolves with the action
     * pressed. Checked every frame by the Player, so a press that lasts one
     * frame is never missed; only presses after the wait starts count.
     * "advance" also counts a left click. The press keeps its usual effect.
     * Await it only in a command or Action handler; saved like other waits.
     * Needs "input".
     * @experimental
     */
    waitFor(actions: InputActionId | readonly InputActionId[]): Promise<string>;
    /** The generator form: `const action = yield ctx.input.waitToken("advance")`. @experimental */
    waitToken(actions: InputActionId | readonly InputActionId[]): InputAwaitToken;
  };
  readonly state: {
    registerProvider<T extends JsonValue>(
      id: string,
      version: number,
      provider: ExtensionStateProvider<T>,
    ): void;
    /**
     * A saved, rollback-aware value: registers a provider that captures and
     * restores it with saves, loads, seeks and rollback. Call it while the
     * extension entry runs, never inside a command or Action. Needs the
     * manifest's "persistence" capability.
     */
    define<T extends JsonValue>(id: string, options: StateOptions<T>): StateStore<T>;
    /**
     * A player-global value, like the gallery's unlocks: kept in the
     * player's profile, shared by every save and new game, never saved
     * with a game or rolled back. Each `set` is written through (the Player
     * writes the profile soon after); `version`/`migrate` work as in
     * `define`. A host without a profile (Preview) keeps it in memory only.
     * Call it while the extension entry runs. Needs "persistence".
     */
    defineGlobal<T extends JsonValue>(id: string, options: StateOptions<T>): StateStore<T>;
  };
  readonly renderer: {
    logicalSize(): LogicalSize;
    /** Creates or atomically replaces a host-owned retained draw node. */
    upsert(id: string, node: RenderNode): boolean;
    remove(id: string): boolean;
    clear(): void;
    drawImage(path: string, bounds: Rect, alpha?: number): void;
    drawAuto(path: string, displayMode: DisplayMode, alpha?: number): void;
    drawRect(bounds: Rect, color: Color): void;
    drawRoundedRect(bounds: Rect, radius: number, color: Color): void;
    drawText(text: string, x: number, y: number, font: string, size: number, color: Color): void;
    measureText(text: string, font: string, size: number): LogicalSize;
  };
  readonly debug: {
    point(source: string, line: number, locals?: Record<string, RuntimeValue>, functionName?: string): Promise<void>;
  };
  /**
   * The other extensions of the game, for packs that work together: check
   * `has("inv")` before emitting an event only that pack hears, and declare
   * such events in the manifest's `events` (`provides`, `consumes`), which
   * `validate` checks across the project's extensions.
   * @experimental
   */
  readonly extensions: {
    has(id: string): boolean;
    list(): readonly string[];
  };
}

const fallbackDisplayMode: DisplayModeTable = Object.freeze({
  TopLeft: 0,
  TopRight: 1,
  BottomLeft: 2,
  BottomRight: 3,
  Top: 4,
  Bottom: 5,
  Left: 6,
  Right: 7,
  Center: 8,
  FitWidthBottom: 9,
  Fit: 10,
  Fill: 11,
});

function runtimeDisplayMode(): DisplayModeTable {
  return globalThis.DisplayMode ?? fallbackDisplayMode;
}

const screenEffectContext: ScreenEffectContext = Object.freeze({
  outgoing: Object.freeze({kind: "screen-texture", slot: "outgoing"}),
  incoming: Object.freeze({kind: "screen-texture", slot: "incoming"}),
  progress: Object.freeze({kind: "effect-parameter", name: "progress"}),
  viewport: Object.freeze({kind: "effect-parameter", name: "viewport"}),
});

function resolveScreenEffectPlan(effect: ScreenEffectPlan | ScreenEffectFactory): ScreenEffectPlan {
  return typeof effect === "function" ? effect(screenEffectContext) : effect;
}

function videoHandle(engine: PrismatiXEngine, id: number): VideoHandle {
  const wait = () => engine.WaitVideo(id);
  return Object.freeze({
    id,
    pause: () => engine.PauseVideo(id),
    resume: () => engine.ResumeVideo(id),
    stop: () => engine.StopVideo(id),
    skip: () => engine.SkipVideo(id),
    status: () => engine.GetVideoStatus(id),
    error: () => engine.GetVideoError(id),
    wait,
    token: () => engine.AwaitVideo(id),
    then: <TResult1 = void, TResult2 = never>(
      onfulfilled?: ((value: void) => TResult1 | PromiseLike<TResult1>) | null,
      onrejected?: ((reason: unknown) => TResult2 | PromiseLike<TResult2>) | null,
    ) => wait().then(onfulfilled, onrejected),
  });
}

function audioHandle(engine: PrismatiXEngine, id: number): AudioHandle {
  const wait = () => engine.WaitAudio(id);
  return Object.freeze({
    id,
    pause: () => engine.PauseAudio(id),
    resume: () => engine.ResumeAudio(id),
    stop: (fadeMilliseconds?: number) => engine.StopAudio(id, fadeMilliseconds),
    seek: (playbackFrame: number) => engine.SeekAudio(id, playbackFrame),
    status: () => engine.GetAudioStatus(id),
    playback: () => engine.GetAudioPlayback(id),
    wait,
    token: () => engine.AwaitAudio(id),
    then: <TResult1 = void, TResult2 = never>(
      onfulfilled?: ((value: void) => TResult1 | PromiseLike<TResult1>) | null,
      onrejected?: ((reason: unknown) => TResult2 | PromiseLike<TResult2>) | null,
    ) => wait().then(onfulfilled, onrejected),
  });
}

// Removes a native listener. On a Player without Engine.off, `on` returns
// nothing; delivery is also gated in the facade for that case.
function removeListener(engine: PrismatiXEngine, listener: unknown): void {
  if (typeof listener === "number" && typeof engine.off === "function") engine.off(listener);
}

function observeModel<T>(
  engine: PrismatiXEngine,
  read: () => T,
  subscriber: ModelSubscriber<T>,
): Unsubscribe {
  let active = true;
  let fingerprint: string | undefined;
  const publish = () => {
    if (!active) return;
    const snapshot = read();
    const nextFingerprint = JSON.stringify(snapshot);
    if (nextFingerprint === fingerprint) return;
    fingerprint = nextFingerprint;
    subscriber(snapshot);
  };
  publish();
  const listener: unknown = engine.on("frame.update", publish);
  return () => {
    if (!active) return;
    active = false;
    removeListener(engine, listener);
  };
}

function subscription(
  engine: PrismatiXEngine,
  event: string,
  handler: (payload: RuntimeValue) => void | Promise<void>,
  once: boolean,
): Unsubscribe {
  let active = true;
  let listener: unknown;
  const stop = () => {
    if (!active) return;
    active = false;
    removeListener(engine, listener);
  };
  listener = engine.on(event, (payload: RuntimeValue) => {
    if (!active) return undefined;
    if (once) stop();
    return handler(payload);
  });
  return stop;
}

function sandboxConsole(): Partial<SandboxConsole> {
  return (globalThis as {console?: Partial<SandboxConsole>}).console ?? {};
}

function jsonCopy<T extends JsonValue>(value: T): T {
  return JSON.parse(JSON.stringify(value)) as T;
}

function defineStateStore<T extends JsonValue>(
  engine: PrismatiXEngine,
  id: string,
  options: StateOptions<T>,
): StateStore<T> {
  let current = jsonCopy(options.initial);
  const migrate = options.migrate;
  engine.RegisterStateProvider<T>(id, options.version ?? 1, {
    capture: () => current,
    restore: (saved) => { current = jsonCopy(saved); },
    ...(migrate === undefined ? {} : {
      migrate: (saved: JsonValue, fromVersion: number, toVersion: number) =>
        migrate.call(options, saved, fromVersion, toVersion),
    }),
  });
  return {
    get: () => current,
    set: (value) => { current = jsonCopy(value); },
    update: (change) => {
      current = jsonCopy(change(current));
      return current;
    },
    reset: () => { current = jsonCopy(options.initial); },
  };
}

function defineGlobalStore<T extends JsonValue>(
  engine: PrismatiXEngine,
  id: string,
  options: StateOptions<T>,
): StateStore<T> {
  const version = options.version ?? 1;
  if (!Number.isInteger(version) || version < 1) throw new RangeError(`${id}: version must be a positive integer`);
  let current: T | undefined;
  const load = (): T => {
    if (current !== undefined) return current;
    const saved = engine.GetProfileData(id) as {version?: unknown; value?: JsonValue} | null;
    if (saved === null || typeof saved !== "object" || typeof saved.version !== "number" || !("value" in saved)) {
      current = jsonCopy(options.initial);
    } else if (saved.version === version) {
      current = jsonCopy(saved.value as T);
    } else if (saved.version < version && options.migrate !== undefined) {
      current = jsonCopy(options.migrate.call(options, saved.value as JsonValue, saved.version, version));
      engine.SetProfileData(id, {version, value: current});
    } else {
      // A newer profile (an older game build) or no migration: start over
      // rather than misread it; the profile's value is left as it was.
      current = jsonCopy(options.initial);
    }
    return current;
  };
  const write = (value: T): T => {
    current = jsonCopy(value);
    engine.SetProfileData(id, {version, value: current});
    return current;
  };
  return {
    get: () => load(),
    set: (value) => { write(value); },
    update: (change) => write(change(load())),
    reset: () => { write(options.initial); },
  };
}

/** @since 0.1 */
export function createPrismatiXContext(engine: PrismatiXEngine = globalThis.Engine): PrismatiXContext {
  return {
    raw: engine,
    displayMode: runtimeDisplayMode(),
    variables: {
      get: (name) => engine.GetVariable(name),
      set: (name, value, scope) => engine.SetVariable(name, value, scope),
    },
    assets: {
      exists: (path) => engine.ResourceExists(path),
      readText: (path) => engine.ReadResourceText(path),
      readBytes: (path) => engine.ReadResourceBytes(path),
      path: (relative) => {
        const folder = engine.ExtensionFolder();
        return folder === "" ? relative : `${folder}/${relative}`;
      },
    },
    random: createRandom(engine),
    ui: {
      push: (route, transition) => engine.PushRoute(route, transition),
      replace: (route, transition) => engine.ReplaceRoute(route, transition),
      back: (transition) => engine.BackRoute(transition),
      showModal: (route, transition) => engine.ShowModal(route, transition),
      closeModal: (first?: string | RouteTransitionOptions, transition?: RouteTransitionOptions) =>
        typeof first === "string" ? engine.CloseModal(transition, first) : engine.CloseModal(first),
      setData: (path, value) => engine.SetUiData(path, value),
      getData: (path) => engine.GetUiData(path),
      text: (key, fallback) => {
        let value: RuntimeValue | null = null;
        try { value = engine.GetUiData(`strings.${key}`); } catch { value = null; }
        return typeof value === "string" && value !== "" ? value : fallback ?? key;
      },
      notify: (text, options) => engine.ShowNotice(text, options?.seconds),
      defineOverlay: (route) => engine.DefineOverlay(route),
      isOpen: (route) => engine.IsRouteOpen(route),
      prompt: <T extends RuntimeValue>(route: string, transition?: RouteTransitionOptions) =>
        engine.ShowPrompt(route, transition) as Promise<T | null>,
      promptToken: (route, transition) => engine.AwaitPrompt(route, transition),
      resolve: (value, route) => engine.ResolvePrompt(value === undefined ? null : value, route),
      setTransition: (outgoing, incoming, transition) => engine.SetRouteTransition(outgoing, incoming, transition),
    },
    progress: {
      hasSeen: (id) => engine.HasSeen(id),
      markSeen: (id) => engine.MarkSeen(id),
      clearCount: () => engine.ClearCount(),
      cgUnlocked: (id) => engine.CGUnlocked(id),
      sceneUnlocked: (id) => engine.SceneUnlocked(id),
      unlockCG: (id) => engine.UnlockCG(id),
      unlockScene: (id) => engine.UnlockScene(id),
    },
    session: {
      dialogue: () => engine.GetDialogue(),
      choices: () => engine.GetChoices(),
      observeDialogue: (subscriber) => observeModel(
        engine, () => engine.GetDialogue(), subscriber,
      ),
      observeChoices: (subscriber) => observeModel(
        engine, () => engine.GetChoices(), subscriber,
      ),
      advance: () => engine.AdvanceDialogue(),
      say: (text, options) => engine.Say(text, options?.speaker, options?.character,
        options?.voice, options?.textId),
      selectChoice: (index) => engine.SelectChoice(index),
      jump: (label) => engine.JumpStory(label),
      call: (label) => engine.CallStory(label),
      onLine: (handler) => subscription(engine, "dialogue.line",
        (payload) => handler(payload as unknown as BacklogEntryModel), false),
      filterLines: (filter) => {
        engine.FilterLines(filter);
        return () => engine.FilterLines(null);
      },
    },
    backlog: {
      entries: () => engine.GetBacklog(),
      observe: (subscriber) => observeModel(
        engine, () => engine.GetBacklog(), subscriber,
      ),
      replayVoice: (sequence) => engine.ReplayBacklogVoice(sequence),
      rollback: (sequence) => engine.RollbackBacklog(sequence),
    },
    settings: {
      get: () => engine.GetSettings(),
      observe: (subscriber) => observeModel(
        engine, () => engine.GetSettings(), subscriber,
      ),
      set: (name, value) => engine.SetSetting(name, value),
    },
    audio: {
      play: (path, options) => audioHandle(
        engine,
        engine.PlayAudio(path, options?.bus, options?.loop,
          options?.fadeMilliseconds, options?.loopPath),
      ),
      from: (handle) => audioHandle(engine, handle),
      playSE: (path) => engine.PlaySE(path),
      playBytes: (bytes, options) => audioHandle(engine, engine.PlayAudioBytes(bytes, options?.bus, options?.loop)),
      voiceLevel: () => engine.GetVoiceLevel(),
      playVoice: (path) => engine.PlayVoice(path),
      stopVoice: () => engine.StopVoice(),
      playBGM: (path, options) => engine.PlayBGM(path, options?.loop, options?.fadeMilliseconds),
      stopBGM: (fadeMilliseconds) => engine.StopBGM(fadeMilliseconds),
      setBGMVolume: (volume) => engine.SetBGMVolume(volume),
      setSEVolume: (volume) => engine.SetSEVolume(volume),
      setVoiceVolume: (volume) => engine.SetVoiceVolume(volume),
      setAmbienceVolume: (volume) => engine.SetAmbienceVolume(volume),
      playAmbience: (path, options) => engine.PlayAmbience(path, options?.loop, options?.fadeMilliseconds),
      stopAmbience: (fadeMilliseconds) => engine.StopAmbience(fadeMilliseconds),
    },
    saves: {
      save: (slot) => engine.Save(slot),
      load: (slot) => engine.Load(slot),
      autosave: () => engine.Autosave(),
      delete: (slot) => engine.DeleteSave(slot),
      query: (slot) => engine.QuerySave(slot),
      list: (count) => engine.ListSaves(count),
    },
    video: {
      play: (path, options) => videoHandle(
        engine, engine.PlayVideo(path, options?.volume, options?.skippable),
      ),
      from: (handle) => videoHandle(engine, handle),
    },
    stage: {
      background: (path, transition) => engine.SetBackground(path, transition),
      backgroundWipe: (path, rulePath, options) => engine.SetBackgroundWipe(path, rulePath, options?.durationSeconds, options?.softness, options?.reverse),
      character: (name, image, options) => engine.SetCharacter(name, image, options?.slot, options?.transition, options?.x, options?.y, options?.scale),
      clearCharacter: (name, transition) => engine.ClearCharacter(name, transition),
      clearCharacters: (transition) => engine.ClearCharacters(transition),
      moveCharacter: (name, slot) => engine.MoveCharacter(name, slot),
      layer: (name, image, options) => {
        if (options?.scaleX !== undefined || options?.scaleY !== undefined || options?.rotation !== undefined)
          engine.SetLayerTransform(name, image, options?.x, options?.y, options?.scaleX ?? options?.scale, options?.scaleY ?? options?.scale, options?.rotation, options?.alpha, options?.z);
        else
          engine.SetLayer(name, image, options?.x, options?.y, options?.scale, options?.alpha, options?.z);
      },
      clearLayer: (name) => engine.ClearLayer(name),
      group: (name, parent) => engine.SetStageGroup(name, parent),
      parent: (name, parent) => engine.SetStageNodeParent(name, parent),
      transform: (name, transform) => engine.SetStageNodeTransform(name, transform),
      order: (name, z, order) => engine.SetStageNodeOrder(name, z, order),
      visible: (name, visible) => engine.SetStageNodeVisibility(name, visible),
      nodeEffect: (name, effect, progress, parameters) => engine.SetStageNodeEffect(name, effect, progress, parameters),
      clearNodeEffect: (name) => engine.ClearStageNodeEffect(name),
      remove: (name) => engine.RemoveStageNode(name),
      particles: (name, preset, options) => engine.SetParticleEmitter(name, preset, options),
      clearParticles: (name) => engine.ClearParticleEmitter(name),
      shake: (options) => engine.Shake(options?.milliseconds, options?.amplitude),
      camera: (options) => engine.SetCamera(options.x ?? 0, options.y ?? 0, options.zoom ?? 1),
      cameraTo: (options) => engine.MoveCamera(options),
      cameraMove: (move, options) => engine.PlayCameraMove(move, options),
      depth: (target, depth, options) => engine.SetDepth(target, depth, options),
      cameraView: () => engine.GetCamera(),
      screenEffect: (effect, amount) => engine.SetScreenEffect(effect, amount),
      clearScreenEffect: (effect) => engine.ClearScreenEffect(effect),
      customEffect: (effect, progress, parameters) => engine.SetCustomEffect(effect, progress, parameters),
      clearCustomEffect: () => engine.ClearCustomEffect(),
      animate: (target, properties) => engine.Animate(target, properties),
    },
    animation: {
      load: (path) => engine.LoadAnimation(path),
      play: (resourceId, options) => engine.PlayAnimation(resourceId, options?.awaitCompletion, options?.speed),
      cancel: (handle) => engine.CancelAnimation(handle),
      pause: (handle) => engine.PauseAnimation(handle),
      resume: (handle) => engine.ResumeAnimation(handle),
      seek: (handle, positionSeconds, apply) => engine.SeekAnimation(handle, positionSeconds, apply),
      finish: (handle, apply) => engine.FinishAnimation(handle, apply),
      status: (handle) => engine.GetAnimationStatus(handle),
      error: (handle) => engine.GetAnimationError(handle),
      onMarker: (handler) => subscription(engine, "timeline.marker",
        (payload) => handler(payload as unknown as TimelineMarkerEvent), false),
      wait: (handle) => engine.WaitAnimation(handle),
      token: (handle) => engine.AwaitAnimation(handle),
    },
    time: {
      wait: (seconds) => engine.WaitSeconds(seconds),
      token: (seconds) => engine.AwaitSeconds(seconds),
    },
    effects: {
      register: (id, effect) => engine.RegisterScreenEffect(id, resolveScreenEffectPlan(effect)),
      play: (id, durationSeconds, parameters) => engine.PlayScreenEffect(id, durationSeconds, parameters),
      stop: (handle) => engine.StopScreenEffect(handle),
      cancel: (handle) => engine.CancelScreenEffect(handle),
      isPlaying: (handle) => engine.IsScreenEffectPlaying(handle),
      status: (handle) => engine.GetScreenEffectStatus(handle),
      wait: (handle) => engine.WaitScreenEffect(handle),
      token: (handle) => engine.AwaitScreenEffect(handle),
    },
    events: {
      on: (event: string, handler: (payload: never) => void | Promise<void>) =>
        subscription(engine, event, handler as (payload: RuntimeValue) => void, false),
      once: (event: string, handler: (payload: never) => void | Promise<void>) =>
        subscription(engine, event, handler as (payload: RuntimeValue) => void, true),
      emit: (event, payload) => engine.emit(event, payload),
      listenerCount: (event) => engine.listenerCount(event),
    },
    frame: {
      onUpdate: (handler) => subscription(engine, "frame.update", (payload) => {
        const delta = Number((payload as {delta?: unknown} | null)?.delta);
        handler(Number.isFinite(delta) ? delta : 0);
      }, false),
    },
    log: {
      info: (...values) => engine.log(...values),
      warn: (...values) => (sandboxConsole().warn ?? engine.log)(...values),
      error: (...values) => (sandboxConsole().error ?? engine.log)(...values),
    },
    get platform() { return engine.GetPlatform(); },
    net: {
      fetch: async (url, options) => {
        const data = await engine.Fetch(url, options);
        return Object.freeze({...data, json: () => JSON.parse(data.text) as unknown});
      },
    },
    input: {
      mouseX: () => engine.GetMouseX(),
      mouseY: () => engine.GetMouseY(),
      leftClick: () => engine.GetLeftClick(),
      rightClick: () => engine.GetRightClick(),
      actionPressed: (action) => engine.IsInputActionPressed(action),
      actionDown: (action) => engine.IsInputActionDown(action),
      events: () => engine.GetInputEvents(),
      consume: (eventId) => engine.ConsumeInputEvent(eventId),
      suppressDefault: (eventId) => engine.SuppressInputDefault(eventId),
      registerAction: (action) => engine.RegisterInputAction(action),
      assignContext: (action, context) => engine.SetInputActionContext(action, context),
      pushContext: (context) => engine.PushInputContext(context),
      popContext: () => engine.PopInputContext(),
      contexts: () => engine.GetInputContexts(),
      bindKey: (action, scancode) => engine.BindInputKey(action, scancode),
      keyBindings: (action) => engine.GetInputKeyBindings(action),
      wheelBinding: (action) => engine.GetInputWheelBinding(action),
      setWheelBinding: (action, direction, threshold) =>
        engine.SetInputWheelBinding(action, direction, threshold),
      keyCode: (name) => engine.GetInputKeyCode(name),
      keyName: (scancode) => engine.GetInputKeyName(scancode),
      rebindKey: (action, key, allowConflict) =>
        engine.RebindInputKey(action, key, allowConflict),
      addKeyBinding: (action, key, allowConflict) =>
        engine.AddInputKeyBinding(action, key, allowConflict),
      removeKeyBinding: (action, key) => engine.RemoveInputKeyBinding(action, key),
      beginKeyCapture: () => engine.BeginInputKeyCapture(),
      keyCaptureActive: () => engine.IsInputKeyCaptureActive(),
      takeCapturedKey: () => engine.TakeCapturedInputKey(),
      cancelKeyCapture: () => engine.CancelInputKeyCapture(),
      namedActionPressed: (action) => engine.IsNamedInputActionPressed(action),
      namedActionDown: (action) => engine.IsNamedInputActionDown(action),
      waitFor: (actions) => engine.WaitInput(actions),
      waitToken: (actions) => engine.AwaitInput(actions),
    },
    state: {
      registerProvider: (id, version, provider) =>
        engine.RegisterStateProvider(id, version, provider),
      define: (id, options) => defineStateStore(engine, id, options),
      defineGlobal: (id, options) => defineGlobalStore(engine, id, options),
    },
    renderer: {
      logicalSize: () => engine.GetLogicalSize(),
      upsert: (id, node) => engine.UpsertRenderNode(id, node),
      remove: (id) => engine.RemoveRenderNode(id),
      clear: () => engine.ClearRenderNodes(),
      drawImage: (path, bounds, alpha) => engine.DrawImage(path, bounds.x, bounds.y, bounds.w, bounds.h, alpha),
      drawAuto: (path, displayMode, alpha) => engine.DrawAuto(path, displayMode, alpha),
      drawRect: (bounds, color) => engine.DrawRect(bounds.x, bounds.y, bounds.w, bounds.h, color.r, color.g, color.b, color.a),
      drawRoundedRect: (bounds, radius, color) => engine.DrawRoundedRect(bounds.x, bounds.y, bounds.w, bounds.h, radius, color.r, color.g, color.b, color.a),
      drawText: (text, x, y, font, size, color) => engine.DrawText(text, x, y, font, size, color.r, color.g, color.b, color.a),
      measureText: (text, font, size) => engine.MeasureText(text, font, size),
    },
    debug: {
      point: (source, line, locals, functionName) => engine.DebugPoint(source, line, locals, functionName),
    },
    extensions: {
      has: (id) => engine.HasExtension(id),
      list: () => engine.ListExtensions(),
    },
  };
}

/**
 * Registers the handler of a Story command the manifest declares. With the
 * generated `prismatix-extension.d.ts`, the id is checked and `args` is typed
 * from the manifest. A command whose manifest says `await: true` holds the
 * Story until an async handler settles or a generator handler returns. Await
 * only Engine waits (`ctx.time`, `ctx.animation`, `ctx.effects`, video and
 * audio handles, `ctx.session.say`): they are saved with the game, while any
 * other pending Promise is rejected by the Player.
 * @since 0.1
 */
export function defineCommand<K extends DeclaredCommandId, TResult = DeclaredCommandResult<K>>(
  id: K,
  handler: DeclaredCommandHandler<K, TResult>,
  engine?: PrismatiXEngine,
): void;
/** @since 0.1 */
export function defineCommand<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>, TResult = unknown>(
  id: CommandIdForExplicitArgs,
  handler: ScriptCommandHandler<TArgs, TResult>,
  engine?: PrismatiXEngine,
): void;
/** @since 0.1 */
export function defineCommand(
  id: string,
  handler: ScriptCommandHandler<Record<string, RuntimeValue>, unknown>,
  engine: PrismatiXEngine = globalThis.Engine,
): void {
  engine.RegisterCommand(id, handler);
}

/**
 * Registers the handler of a UI Action the manifest declares. Its `reentry`
 * decides what another press does while it runs (allow, ignoreWhileRunning,
 * restart). Same id/argument typing and wait rules as `defineCommand`.
 * @since 0.1
 */
export function defineAction<K extends DeclaredActionId>(
  id: K,
  handler: DeclaredActionHandler<K>,
  engine?: PrismatiXEngine,
): void;
/** @since 0.1 */
export function defineAction<TArgs extends Record<string, RuntimeValue> = Record<string, RuntimeValue>>(
  id: ActionIdForExplicitArgs,
  handler: ScriptActionHandler<TArgs>,
  engine?: PrismatiXEngine,
): void;
/** @since 0.1 */
export function defineAction(
  id: string,
  handler: ScriptActionHandler<Record<string, RuntimeValue>>,
  engine: PrismatiXEngine = globalThis.Engine,
): void {
  engine.RegisterAction(id, handler);
}

/**
 * Registers a declarative full-screen transition. The factory runs once and
 * receives symbolic outgoing/incoming textures plus progress and viewport
 * parameters. Native Renderer2D resolves those symbols and performs every
 * per-frame tile/blend/slide operation without JavaScript draw calls.
 * @since 0.1
 */
export function defineScreenEffect(
  id: string,
  effect: ScreenEffectPlan | ScreenEffectFactory,
  engine: PrismatiXEngine = globalThis.Engine,
): boolean {
  return engine.RegisterScreenEffect(id, resolveScreenEffectPlan(effect));
}

/**
 * Alias that makes route-transition intent explicit.
 * @since 0.1
 */
export const defineScreenTransition = defineScreenEffect;

// Layout and motion helpers ------------------------------------------------
// Plain functions for laying out render nodes and screen data without
// computing rectangles by hand, and a small presentation tween. They call
// nothing in the Player but `ctx.frame.onUpdate`.

/**
 * `area` shrunk by `inset` on every side, or by `[left, top, right, bottom]`.
 * @since 0.1
 */
export function insetRect(area: Rect, inset: number | readonly [number, number, number, number]): Rect {
  const [left, top, right, bottom] = typeof inset === "number" ? [inset, inset, inset, inset] : inset;
  return {x: area.x + left, y: area.y + top, w: Math.max(0, area.w - left - right), h: Math.max(0, area.h - top - bottom)};
}

/**
 * A `w` x `h` box placed in `area` (centred by default; 0 is the left/top edge, 1 the right/bottom).
 * @since 0.1
 */
export function placeRect(area: Rect, w: number, h: number, align: readonly [x: number, y: number] = [0.5, 0.5]): Rect {
  return {x: area.x + (area.w - w) * align[0], y: area.y + (area.h - h) * align[1], w, h};
}

/** @since 0.1 */
export interface StackOptions {
  /** Space between the items, in pixels (default 0). */
  readonly gap?: number;
  /** Each item's size along the stack; default: the area divided evenly. */
  readonly size?: number;
}

/**
 * `count` boxes side by side across `area`, left to right.
 * @since 0.1
 */
export function layoutRow(area: Rect, count: number, options: StackOptions = {}): Rect[] {
  const gap = options.gap ?? 0;
  const size = options.size ?? (count > 0 ? (area.w - gap * (count - 1)) / count : 0);
  return Array.from({length: Math.max(0, count)}, (_, index) => ({x: area.x + index * (size + gap), y: area.y, w: size, h: area.h}));
}

/**
 * `count` boxes stacked down `area`, top to bottom.
 * @since 0.1
 */
export function layoutColumn(area: Rect, count: number, options: StackOptions = {}): Rect[] {
  const gap = options.gap ?? 0;
  const size = options.size ?? (count > 0 ? (area.h - gap * (count - 1)) / count : 0);
  return Array.from({length: Math.max(0, count)}, (_, index) => ({x: area.x, y: area.y + index * (size + gap), w: area.w, h: size}));
}

/**
 * `count` cells filling `area` in `columns` columns, row by row (rows: enough for `count`).
 * @since 0.1
 */
export function layoutGrid(area: Rect, count: number, options: {readonly columns: number; readonly rows?: number; readonly gap?: number}): Rect[] {
  const columns = Math.max(1, Math.floor(options.columns));
  const rows = Math.max(1, options.rows ?? Math.ceil(count / columns));
  const gap = options.gap ?? 0;
  const w = (area.w - gap * (columns - 1)) / columns;
  const h = (area.h - gap * (rows - 1)) / rows;
  return Array.from({length: Math.max(0, count)}, (_, index) => ({
    x: area.x + (index % columns) * (w + gap), y: area.y + Math.floor(index / columns) * (h + gap), w, h}));
}

/** @since 0.1 */
export type EaseName = "linear" | "easeIn" | "easeOut" | "easeInOut" | "backOut";

/**
 * The easing curves the UI animation API names, as functions of 0..1.
 * @since 0.1
 */
export const easing: Readonly<Record<EaseName, (t: number) => number>> = Object.freeze({
  linear: (t: number) => t,
  easeIn: (t: number) => t * t,
  easeOut: (t: number) => 1 - (1 - t) * (1 - t),
  easeInOut: (t: number) => (t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t)),
  backOut: (t: number) => 1 + 2.70158 * (t - 1) ** 3 + 1.70158 * (t - 1) ** 2,
});

/** @since 0.1 */
export interface TweenOptions {
  readonly from: number;
  readonly to: number;
  readonly seconds: number;
  readonly ease?: EaseName;
  /** Called every frame with the current value, last with `to`. */
  readonly onUpdate: (value: number) => void;
  readonly onDone?: () => void;
}

/**
 * A number moving from `from` to `to` over `seconds` of frames
 * (`ctx.frame.onUpdate`): presentation only, never saved; the result stops
 * it early. Publish screen data or move a render node from `onUpdate`.
 * @experimental
 * @since 0.1
 */
export function tweenValue(context: Pick<PrismatiXContext, "frame">, options: TweenOptions): Unsubscribe {
  const curve = easing[options.ease ?? "easeOut"];
  let elapsed = 0;
  let stop: Unsubscribe = () => undefined;
  const step = (delta: number): void => {
    elapsed += Math.max(0, delta);
    const t = options.seconds <= 0 ? 1 : Math.min(1, elapsed / options.seconds);
    options.onUpdate(options.from + (options.to - options.from) * curve(t));
    if (t >= 1) { stop(); options.onDone?.(); }
  };
  stop = context.frame.onUpdate(step);
  if (options.seconds <= 0) step(0);
  return () => stop();
}
