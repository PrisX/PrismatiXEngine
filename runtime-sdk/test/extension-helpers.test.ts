import {createPrismatiXContext, defineAction, defineCommand, insetRect, isAbortError, layoutColumn, layoutGrid, layoutRow,
  placeRect, tweenValue} from "../src/index.js";
import type {AbortError, CancellationSignal, EngineAwaitToken, ExtensionStateProvider, JsonValue,
  PrismatiXEngine, RuntimeValue} from "../src/index.js";

// Plain assertions: this package compiles without Node.js types, like the
// sandbox it describes.
function equal(actual: unknown, expected: unknown, message: string): void {
  if (JSON.stringify(actual) !== JSON.stringify(expected))
    throw new Error(`${message}: ${JSON.stringify(actual)} !== ${JSON.stringify(expected)}`);
}
async function test(name: string, body: () => void | Promise<void>): Promise<void> {
  try { await body(); }
  catch (error) { throw new Error(`${name}: ${String(error)}`); }
}

function fakeEngine() {
  // Like the Player: `on` returns a listener id that `off` removes natively.
  const handlers = new Map<string, {id: number; handler: (payload: RuntimeValue) => unknown}[]>();
  const providers = new Map<string, {version: number; provider: ExtensionStateProvider}>();
  const logged: string[] = [];
  const profile = new Map<string, RuntimeValue>();
  const registered = new Map<string, (...values: never[]) => unknown>();
  let nextListener = 1;
  const engine = {
    log: (...values: unknown[]) => { logged.push(`info:${values.join(" ")}`); },
    on: (event: string, handler: (payload: RuntimeValue) => unknown) => {
      const id = nextListener++;
      handlers.set(event, [...handlers.get(event) ?? [], {id, handler}]);
      return id;
    },
    off: (id: number) => {
      for (const [event, list] of handlers) {
        const kept = list.filter((listener) => listener.id !== id);
        if (kept.length === list.length) continue;
        handlers.set(event, kept);
        return true;
      }
      return false;
    },
    listenerCount: (event?: string) => event === undefined
      ? [...handlers.values()].reduce((total, list) => total + list.length, 0)
      : handlers.get(event)?.length ?? 0,
    emit: async () => undefined,
    RegisterStateProvider: (id: string, version: number, provider: ExtensionStateProvider) => {
      providers.set(id, {version, provider});
    },
    RegisterCommand: (id: string, handler: (...values: never[]) => unknown) => { registered.set(id, handler); },
    RegisterAction: (id: string, handler: (...values: never[]) => unknown) => { registered.set(id, handler); },
    AwaitSeconds: (seconds: number) => ({kind: "timer", seconds}),
    GetDialogue: () => ({active: false}),
    GetProfileData: (id: string) => profile.get(id) ?? null,
    SetProfileData: (id: string, value: RuntimeValue) => {
      if (value === null) profile.delete(id); else profile.set(id, JSON.parse(JSON.stringify(value)) as RuntimeValue);
      return true;
    },
  } as unknown as PrismatiXEngine;
  const fire = async (event: string, payload: RuntimeValue) => {
    for (const {handler} of [...handlers.get(event) ?? []]) await handler(payload);
  };
  return {engine, fire, providers, logged, registered, profile};
}

await test("events.on, once and frame.onUpdate can be stopped", async () => {
  const {engine, fire} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  const seen: string[] = [];
  const stop = ctx.events.on("save.written", ({slot}) => { seen.push(`on:${slot}`); });
  ctx.events.once("save.written", (payload) => { seen.push(`once:${payload.slot}`); });
  const stopFrame = ctx.frame.onUpdate((delta) => { seen.push(`frame:${delta}`); });
  await fire("save.written", {slot: "3"});
  await fire("save.written", {slot: "4"});
  await fire("frame.update", {delta: "0.25"});
  stop();
  stopFrame();
  await fire("save.written", {slot: "5"});
  await fire("frame.update", {delta: "0.5"});
  equal(seen, ["on:3", "once:3", "on:4", "frame:0.25"], "mismatch");
});

await test("unsubscribing removes the native listener", async () => {
  const {engine, fire} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  const stop = ctx.events.on("save.written", () => undefined);
  ctx.events.once("save.written", () => undefined);
  const stopFrame = ctx.frame.onUpdate(() => undefined);
  const stopObserving = ctx.session.observeDialogue(() => undefined);
  const stopMarkers = ctx.animation.onMarker(() => undefined);
  equal([ctx.events.listenerCount("save.written"), ctx.events.listenerCount()], [2, 5], "subscribed");
  await fire("save.written", {slot: "1"});
  equal(ctx.events.listenerCount("save.written"), 1, "once removes itself after the first delivery");
  stop();
  stop();
  stopFrame();
  stopObserving();
  stopMarkers();
  equal(ctx.events.listenerCount(), 0, "every unsubscribe reaches Engine.off");
});

await test("handlers receive an abort signal and recognise AbortError", () => {
  const {engine, registered} = fakeEngine();
  let signal: CancellationSignal | undefined;
  defineCommand("game.wait", (_args, context) => { signal = context.abortSignal; }, engine);
  defineAction("game.open", (_args, context) => { signal ??= context.abortSignal; }, engine);
  const reason = Object.assign(new Error("Story command 'game.wait' was cancelled (skip)"),
    {name: "AbortError", code: "PXJS7301", kind: "skip"}) as AbortError;
  const fakeSignal = {aborted: true, reason} as unknown as CancellationSignal;
  (registered.get("game.wait") as (args: unknown, context: unknown) => void)({}, {abortSignal: fakeSignal});
  equal(signal?.reason?.kind, "skip", "the command context carries the signal");
  equal([isAbortError(reason), isAbortError(new Error("x")), isAbortError(null)], [true, false, false],
    "isAbortError");
});

await test("state.define keeps a JSON value that saves, restores and migrates", () => {
  const {engine, providers} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  const affection = ctx.state.define("game.affection", {version: 2, initial: {score: 0},
    migrate: (saved, from) => from === 1 ? {score: Number((saved as {value?: number}).value ?? 0)} : saved as {score: number}});
  affection.update((current) => ({score: current.score + 3}));
  const registeredProvider = providers.get("game.affection");
  equal(registeredProvider?.version, 2, "mismatch");
  const captured = registeredProvider!.provider.capture();
  equal(captured, {score: 3}, "mismatch");
  affection.set({score: 10});
  registeredProvider!.provider.restore(captured as JsonValue);
  equal(affection.get(), {score: 3}, "mismatch");
  equal(registeredProvider!.provider.migrate?.({value: 7}, 1, 2), {score: 7}, "mismatch");
  affection.reset();
  equal(affection.get(), {score: 0}, "mismatch");
});

await test("state.defineGlobal keeps a player-global value in the profile, not in saves", () => {
  const {engine, providers, profile} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  const unlocked = ctx.state.defineGlobal<string[]>("unlocked", {initial: []});
  equal(unlocked.get(), [], "starts at initial");
  unlocked.update((list) => [...list, "蒼月"]);
  equal(profile.get("unlocked"), {version: 1, value: ["蒼月"]}, "each change is written through");
  equal(providers.has("unlocked"), false, "it is no saved state provider (never in saves, never rolled back)");
  // Another session of the same player reads it back; an older shape migrates.
  const again = createPrismatiXContext(engine).state.defineGlobal<string[]>("unlocked", {initial: []});
  equal(again.get(), ["蒼月"], "read back from the profile");
  profile.set("old", {version: 1, value: "a,b"});
  const migrated = createPrismatiXContext(engine).state.defineGlobal<string[]>("old", {version: 2, initial: [],
    migrate: (saved) => String(saved).split(",")});
  equal(migrated.get(), ["a", "b"], "migrate runs for an older version");
  equal(profile.get("old"), {version: 2, value: ["a", "b"]}, "and the migrated value is written back");
  profile.set("newer", {version: 9, value: 1});
  equal(createPrismatiXContext(engine).state.defineGlobal("newer", {initial: 0}).get(), 0,
    "a newer version than this build knows starts over");
  unlocked.reset();
  equal(profile.get("unlocked"), {version: 1, value: []}, "reset writes initial");
});

await test("log writes info through Engine.log", () => {
  const {engine, logged} = fakeEngine();
  createPrismatiXContext(engine).log.info("hello", 2);
  equal(logged, ["info:hello 2"], "mismatch");
});

await test("generator handlers yield Engine await tokens", () => {
  const {engine, registered} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  defineCommand("game.pause", function* (): Generator<EngineAwaitToken, void, unknown> {
    yield ctx.time.token(0.5);
  }, engine);
  defineAction("game.open", function* (_args, context) {
    if (!context.preview) yield ctx.time.token(0.1);
  }, engine);
  const generator = registered.get("game.pause")!() as Generator<EngineAwaitToken>;
  equal(generator.next().value, {kind: "timer", seconds: 0.5}, "mismatch");
});


await test("layout helpers place boxes without hand-computed rectangles", () => {
  const area = {x: 100, y: 50, w: 400, h: 300};
  equal(insetRect(area, 10), {x: 110, y: 60, w: 380, h: 280}, "inset");
  equal(placeRect(area, 100, 50), {x: 250, y: 175, w: 100, h: 50}, "centred");
  equal(placeRect(area, 100, 50, [1, 0]), {x: 400, y: 50, w: 100, h: 50}, "top right");
  equal(layoutRow(area, 4, {gap: 0}).map((rect) => rect.x), [100, 200, 300, 400], "row");
  equal(layoutColumn(area, 2, {gap: 20}).map((rect) => [rect.y, rect.h]), [[50, 140], [210, 140]], "column");
  equal(layoutGrid({x: 0, y: 0, w: 220, h: 100}, 5, {columns: 3, gap: 20}).map((rect) => [rect.x, rect.y, rect.w]),
    [[0, 0, 60], [80, 0, 60], [160, 0, 60], [0, 60, 60], [80, 60, 60]], "grid");
});

await test("tweenValue moves a number over frames and stops at its end", async () => {
  const {engine, fire} = fakeEngine();
  const ctx = createPrismatiXContext(engine);
  const values: number[] = [];
  let done = false;
  tweenValue(ctx, {from: 0, to: 10, seconds: 1, ease: "linear", onUpdate: (value) => values.push(value),
    onDone: () => { done = true; }});
  for (const delta of ["0.25", "0.25", "0.75", "0.5"]) await fire("frame.update", {delta});
  equal([values, done, ctx.events.listenerCount("frame.update")], [[2.5, 5, 10], true, 0], "tween");
});

await test("net.fetch hands the request to the engine and parses the answer on request", async () => {
  const asked: unknown[] = [];
  const engine = {
    Fetch: async (url: string, options?: unknown) => {
      asked.push([url, options]);
      return {status: 200, ok: true, text: "{\"top\":[\"Aoi\"]}", contentType: "application/json", error: ""};
    },
  } as unknown as PrismatiXEngine;
  const ctx = createPrismatiXContext(engine);
  const answer = await ctx.net.fetch("https://api.example.com/top", {method: "POST", body: "{}"});
  equal(asked, [["https://api.example.com/top", {method: "POST", body: "{}"}]], "the request");
  equal([answer.status, answer.ok, answer.json()], [200, true, {top: ["Aoi"]}], "the answer");
});

await test("session.filterLines hands the filter to the engine and the returned function removes it", async () => {
  const set: unknown[] = [];
  const engine = {FilterLines: (filter: unknown) => { set.push(filter); }} as unknown as PrismatiXEngine;
  const ctx = createPrismatiXContext(engine);
  const filter = (line: {readonly text: string}) => line.text.toUpperCase();
  const remove = ctx.session.filterLines(filter);
  remove();
  equal(set, [filter, null], "set, then removed");
});
