import assert from "node:assert/strict";
import test from "node:test";

import {
  Button,
  Component,
  Group,
  Scene,
  actions,
  compileJsxUi,
  fadeIn,
  fadeOut,
  fire,
  goTo,
  pop,
  pulse,
  run,
  scaleIn,
  setParam,
  setVar,
  shake,
  slideIn,
  slideOut,
  stateMachine,
  tween,
  wait,
  when,
  type AuthoringDiagnostic,
  type JsonValue,
  type UiStateMachine,
} from "../src/index.js";
import {jsx, jsxs, type UiElement} from "../src/jsx-runtime.js";

type Json = JsonValue;
type Doc = {
  nodes: {id: string; name: string}[];
  animations?: {clips: {id: string; name: string; duration: number; loop: boolean;
    tracks: {id: string; nodeId: string; property: string; keys: {id: string; time: number; value: Json; easing: string}[]}[]}[];
  stateMachine: {entryStateId: string; parameters: {name: string; type: string; defaultValue: Json}[];
    states: {id: string; name: string; clipId: string; position: {x: number; y: number}}[];
    transitions: {fromStateId: string | null; toStateId: string; hasExitTime: boolean; exitTime: number;
      duration: number; priority: number; conditions: {parameter: string; operator: string; value: Json}[]}[]}};
  behaviorGraph: {nodes: {id: string; kind: string; properties: Record<string, Json>; arguments: Record<string, Json>}[];
    links: {fromNodeId: string; fromPin: string; toNodeId: string; toPin: string}[]; groups: {title: string}[]};
  behaviorTriggers: {nodeId: string; signal: string; entryNodeId: string; reentry: string}[];
  visualStateGroups: {id: string; defaultState: string; states: {id: string; overrides: {nodeId: string; property: string; value: Json}[]}[];
    transitions: {from: string; to: string; duration: number; easing: string}[]}[];
};

const path = "Content/UI/Motion.tsx";

function scene(props: Record<string, unknown>, children: UiElement[]): UiElement {
  return jsx(Scene, {name: "Motion", width: 1280, height: 720, ...props,
    children: jsxs(Group, {name: "Root", fill: true, children})});
}

function compile(element: UiElement) {
  return compileJsxUi(element, {path, kind: "scene"});
}

function valid(element: UiElement): Doc {
  const result = compile(element);
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics, null, 2));
  return result.value as unknown as Doc;
}

function codes(element: UiElement): AuthoringDiagnostic[] {
  return [...compile(element).diagnostics];
}

function find(diagnostics: readonly AuthoringDiagnostic[], code: string): AuthoringDiagnostic {
  const found = diagnostics.find((item) => item.code === code);
  assert.ok(found, `expected ${code} in ${JSON.stringify(diagnostics, null, 2)}`);
  return found;
}

const clip = (doc: Doc, name: string) => doc.animations!.clips.find((item) => item.name === name)!;
const stateId = (doc: Doc, name: string) => doc.animations!.stateMachine.states.find((item) => item.name === name)!.id;

test("presets are plain JSON with Studio-aligned defaults", () => {
  assert.deepEqual(fadeIn(), {preset: "fade", from: 0, to: 1, duration: 600, ease: "easeOut"});
  assert.deepEqual(fadeOut(300), {preset: "fade", from: 1, to: 0, duration: 300, ease: "easeIn"});
  assert.deepEqual(fadeIn({duration: 400, delay: "0.2s"}),
    {preset: "fade", from: 0, to: 1, duration: 400, delay: "0.2s", ease: "easeOut"});
  assert.deepEqual(slideIn("left"), {preset: "slide", mode: "in", direction: "left", distance: 48, duration: 600, ease: "easeOut"});
  assert.deepEqual(JSON.parse(JSON.stringify(pulse())), pulse());
  assert.deepEqual(stateMachine({initial: "a", states: {a: {}}}),
    {format: "PrismatiXStateMachine", version: 1, initial: "a", states: {a: {}}});
});

test("animate and exit become the scene's enter and exit states", () => {
  const doc = valid(scene({}, [
    jsx(Group, {name: "Logo", fill: true, animate: [fadeIn(400), slideIn("up", {distance: 20})],
      exit: fadeOut({duration: 300, delay: 100})}),
    jsx(Group, {name: "Badge", animate: scaleIn({from: 0.5})}),
  ]));
  const logo = doc.nodes.find((node) => node.name === "Logo")!.id;
  const badge = doc.nodes.find((node) => node.name === "Badge")!.id;
  const enter = clip(doc, "enter");
  assert.equal(enter.duration, 0.6);
  assert.deepEqual(enter.tracks.map((track) => [track.nodeId === logo ? "Logo" : "Badge", track.property]),
    [["Logo", "opacity"], ["Logo", "translation"], ["Badge", "scale"], ["Badge", "pivot"]]);
  // Rising into place starts below it.
  assert.deepEqual(enter.tracks[1]!.keys.map((key) => key.value),
    [{type: "vec2", x: 0, y: 20}, {type: "vec2", x: 0, y: 0}]);
  assert.deepEqual(enter.tracks[2]!.keys.map((key) => [key.time, key.value]),
    [[0, {type: "vec2", x: 0.5, y: 0.5}], [0.6, {type: "vec2", x: 1, y: 1}]]);
  assert.equal(enter.tracks[2]!.nodeId, badge);
  const exit = clip(doc, "exit");
  // A delay holds the starting look.
  assert.deepEqual(exit.tracks[0]!.keys.map((key) => [key.time, key.value, key.easing]),
    [[0, 1, "linear"], [0.1, 1, "easeIn"], [0.4, 0, "easeIn"]]);
  assert.equal(doc.animations!.stateMachine.entryStateId, stateId(doc, "enter"));
  assert.deepEqual(doc.animations!.stateMachine.states.map((state) => [state.name, state.position]),
    [["enter", {x: 0, y: 0}], ["exit", {x: 240, y: 0}]]);
});

test("with a state machine, animate joins the state the scene opens in and exit joins exit", () => {
  const result = compile(scene({animations: stateMachine({initial: "in", states: {
    in: {play: {Logo: fadeIn()}, next: {after: 1000, to: "exit"}}}})}, [
    jsx(Group, {name: "Logo"}),
    jsx(Group, {name: "Title", animate: slideIn("up"), exit: fadeOut()}),
  ]));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.diagnostics, []);
  const doc = result.value as unknown as Doc;
  assert.deepEqual(doc.animations!.stateMachine.states.map((state) => state.name), ["in", "exit"]);
  assert.deepEqual(clip(doc, "in").tracks.map((track) => track.property), ["opacity", "translation"]);
  assert.deepEqual(clip(doc, "exit").tracks.map((track) => track.property), ["opacity"]);
});

test("tweens take the cubic, quintic and exponential ease-outs; a state transition does not", () => {
  const doc = valid(scene({}, [jsx(Group, {name: "Logo", animate: [
    tween({opacity: 0}, {opacity: 1}, {delay: 100, duration: 300, ease: "easeOutCubic"}),
    tween({scale: 0.5}, {scale: 1}, {duration: 300, ease: "easeOutQuint"}),
    tween({offset: [10, 0]}, {offset: [0, 0]}, {duration: 300, ease: "easeOutExpo"})]})]));
  const tracks = doc.animations!.clips.flatMap((item) => item.tracks);
  const easing = (property: string) => tracks.find((track) => track.property === property)!.keys.map((key) => key.easing);
  assert.deepEqual(easing("opacity"), ["linear", "easeOutCubic", "easeOutCubic"]);
  assert.deepEqual(easing("scale"), ["easeOutQuint", "easeOutQuint"]);
  assert.deepEqual(easing("translation"), ["easeOutExpo", "easeOutExpo"]);
  const state = codes(scene({}, [jsx(Button, {name: "B", text: "B", states: {hover: {scale: 1.1}},
    transition: {duration: 120, ease: "easeOutExpo" as never}})]));
  assert.match(find(state, "PXSDKUIANIM1002").hint ?? "", /backOut/u);
});

test("every preset lowers to keys inside its clip", () => {
  const doc = valid(scene({animations: stateMachine({initial: "a", states: {
    a: {play: {A: pop(), B: shake({times: 2}), C: tween({opacity: 0, tint: "#FF0000"}, {opacity: 1}),
      D: slideOut("left")}, next: {on: "go", to: "b"}},
    b: {play: {A: pulse({duration: "1s"})}},
  }})}, ["A", "B", "C", "D"].map((name) => jsx(Group, {name}))));
  const a = clip(doc, "a");
  for (const track of a.tracks) {
    const times = track.keys.map((key) => key.time);
    assert.deepEqual(times, [...times].sort((x, y) => x - y));
    assert.ok(times.every((time) => time >= 0 && time <= a.duration), `${track.property} keys fit the clip`);
  }
  const pick = (node: string, property: string) =>
    a.tracks.find((track) => track.nodeId === doc.nodes.find((item) => item.name === node)!.id && track.property === property)!;
  assert.deepEqual(pick("A", "scale").keys.map((key) => (key.value as {x: number}).x), [0.6, 1.08, 1]);
  assert.equal(pick("B", "translation").keys.length, 6);
  assert.deepEqual(pick("C", "modulate").keys.map((key) => key.value),
    [{type: "color", value: "#FF0000FF"}, {type: "color", value: "#FFFFFFFF"}]);
  assert.deepEqual(pick("D", "translation").keys.map((key) => key.value),
    [{type: "vec2", x: 0, y: 0}, {type: "vec2", x: -48, y: 0}]);
  const b = clip(doc, "b");
  assert.equal(b.loop, true);
  assert.equal(b.duration, 1);
});

test("a state machine compiles to transitions, parameters and the graph that runs timers and steps", () => {
  const machine = stateMachine({
    initial: "intro",
    params: {hovered: false, volume: 0},
    states: {
      intro: {play: {Logo: fadeIn(600)}, next: {after: 1500, to: "idle", blend: 200}, onEnter: run("demo.ping")},
      idle: {play: {Logo: pulse()}, next: [{if: {hovered: true}, to: "focus"}, {on: "leave", to: "outro"}]},
      focus: {next: ["idle", {if: {volume: {gt: 0.5}}, to: "outro", priority: 2}]},
      outro: {play: {Logo: fadeOut(400)}, onEnd: actions.screen.title},
    },
    any: [{on: "skip", to: "outro"}],
    editor: {positions: {intro: [10, 20]}},
  });
  const doc = valid(scene({animations: machine}, [jsx(Group, {name: "Logo", fill: true})]));
  const sm = doc.animations!.stateMachine;
  assert.deepEqual(sm.parameters.map((item) => [item.name, item.type, item.defaultValue]),
    [["hovered", "bool", false], ["volume", "number", 0], ["leave", "trigger", false], ["skip", "trigger", false]]);
  const name = new Map(sm.states.map((state) => [state.id, state.name]));
  assert.deepEqual(sm.transitions.map((item) => [item.fromStateId === null ? "*" : name.get(item.fromStateId),
    name.get(item.toStateId), item.hasExitTime, item.priority,
    item.conditions.map((condition) => `${condition.parameter} ${condition.operator} ${String(condition.value)}`)]), [
    ["idle", "focus", false, 0, ["hovered equal true"]],
    ["idle", "outro", false, 0, ["leave triggered true"]],
    ["focus", "idle", true, 0, []],
    ["focus", "outro", false, 2, ["volume greater 0.5"]],
    ["*", "outro", false, 0, ["skip triggered true"]],
  ]);
  assert.deepEqual(sm.states[0]!.position, {x: 10, y: 20});
  // The timer and the steps run from the root's state signals.
  const root = doc.nodes[0]!.id;
  assert.deepEqual(doc.behaviorTriggers.map((item) => [item.nodeId === root, item.signal, item.reentry]),
    [[true, "animationStateEntered", "restart"], [true, "animationStateFinished", "allow"]]);
  const kinds = doc.behaviorGraph.nodes.map((node) => node.kind);
  assert.deepEqual(kinds, ["signalEntry", "compare", "branch", "action", "delay", "travelAnimationState",
    "signalEntry", "compare", "branch", "action"]);
  const nodes = doc.behaviorGraph.nodes;
  assert.deepEqual(nodes[1]!.properties, {operator: "Equal", right: "intro"});
  assert.deepEqual(nodes[4]!.properties, {seconds: 1.5});
  assert.deepEqual(nodes[5]!.properties, {state: "idle", duration: 0.2});
  assert.deepEqual(nodes[9]!.properties, {action: "title.open"});
  assert.ok(doc.behaviorGraph.links.some((link) => link.fromNodeId === nodes[0]!.id && link.fromPin === "arg:state" &&
    link.toNodeId === nodes[1]!.id && link.toPin === "left"));
  assert.deepEqual(doc.behaviorGraph.groups.map((group) => group.title), ["State entered", "State finished"]);
});

test("recompiling gives identical bytes and ids never come from authors", () => {
  const build = () => scene({animations: stateMachine({initial: "a", states: {
    a: {play: {Logo: fadeIn()}, next: {after: "2s", to: "b"}}, b: {play: {Logo: fadeOut()}}}})}, [
    jsx(Group, {name: "Logo"}),
    jsx(Button, {name: "Go", text: "Go", states: {hover: {scale: 1.05}}, on: {clicked: [goTo("b"), wait(100)]}}),
  ]);
  const first = JSON.stringify(valid(build()));
  assert.equal(JSON.stringify(valid(build())), first);
  const uuids = first.match(/[0-9a-f]{8}-[0-9a-f]{4}-5[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}/gu) ?? [];
  assert.ok(uuids.length > 20);
});

test("interaction states become a Visual State Group switched by the node's own signals", () => {
  const doc = valid(scene({}, [jsx(Button, {name: "Start", text: "Start",
    states: {hover: {scale: 1.05, tint: "#FFEEDD"}, pressed: {scale: [0.97, 0.95], offset: [0, 2]}},
    transition: {duration: 80, ease: "backOut"}, on: {pointerEntered: setVar("hovering", true)}})]));
  const start = doc.nodes.find((node) => node.name === "Start")!.id;
  const [group] = doc.visualStateGroups;
  assert.equal(group!.id, "Start.states");
  assert.deepEqual(group!.states.map((state) => [state.id, state.overrides.map((item) => item.property)]),
    [["idle", []], ["hover", ["scale", "modulate"]], ["pressed", ["scale", "translation"]]]);
  assert.ok(group!.states.every((state) => state.overrides.every((item) => item.nodeId === start)));
  assert.equal(group!.transitions.length, 6);
  assert.ok(group!.transitions.every((item) => item.duration === 0.08 && item.easing === "backOut"));
  assert.deepEqual(doc.behaviorTriggers.map((item) => item.signal), ["pointerEntered", "pointerExited", "pointerDown", "pointerUp"]);
  // A handler for the same signal runs after the state switch.
  const entered = doc.behaviorTriggers[0]!.entryNodeId;
  const next = (from: string) => doc.behaviorGraph.links.find((link) => link.fromNodeId === from && link.toPin === "in")!.toNodeId;
  const first = doc.behaviorGraph.nodes.find((node) => node.id === next(entered))!;
  const second = doc.behaviorGraph.nodes.find((node) => node.id === next(first.id))!;
  assert.deepEqual([first.kind, first.arguments], ["action", {group: "Start.states", state: "hover"}]);
  assert.deepEqual([second.kind, second.properties], ["setVariable", {name: "hovering", value: true}]);
});

test("on handlers chain steps, and a branch in the middle runs as a Sequence", () => {
  const doc = valid(scene({animations: stateMachine({initial: "a", params: {mood: 0},
    states: {a: {next: {on: "go", to: "b"}}, b: {}}})}, [jsx(Button, {name: "Go", text: "Go", on: {clicked: [
    when({var: "met", is: true}, [fire("go")], [setParam("mood", 2)]),
    wait("250ms"),
    run(actions.screen.open("extras"), {wait: true}),
  ]}})]));
  const kinds = doc.behaviorGraph.nodes.map((node) => node.kind);
  assert.deepEqual(kinds, ["signalEntry", "sequence", "getVariable", "compare", "branch",
    "setAnimationParameter", "setAnimationParameter", "delay", "action"]);
  const sequence = doc.behaviorGraph.nodes[1]!.id;
  assert.deepEqual(doc.behaviorGraph.links.filter((link) => link.fromNodeId === sequence).map((link) => link.fromPin),
    ["step000", "step001", "step002"]);
  assert.deepEqual(doc.behaviorGraph.nodes[8]!.properties, {action: "screen.open", wait: true});
  assert.deepEqual(doc.behaviorGraph.nodes[8]!.arguments, {argument: "extras"});
});

test("hand-written canonical blocks still compile unchanged", () => {
  const raw: JsonValue = {clips: [{id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b12", name: "enter", duration: 0.6, loop: false,
    tracks: []}], stateMachine: {entryStateId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b16", parameters: [], transitions: [],
    states: [{id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b16", name: "enter", clipId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b12",
      position: {x: 0, y: 0}}]}};
  const doc = valid(scene({animations: raw}, [jsx(Button, {name: "Again", text: "Again", on: {clicked: goTo("enter")}})]));
  assert.deepEqual(doc.animations, raw);
  assert.equal(doc.behaviorGraph.nodes.at(-1)!.kind, "travelAnimationState");
});

test("mistakes are reported with codes and hints", () => {
  const logo = jsx(Group, {name: "Logo"});
  const machine = (definition: Record<string, unknown>) =>
    ({format: "PrismatiXStateMachine", version: 1, ...definition}) as unknown as UiStateMachine;
  const check = (element: UiElement, code: string, fragment: RegExp, severity: "error" | "warning" = "error") => {
    const diagnostic = find(codes(element), code);
    assert.equal(diagnostic.severity, severity, code);
    assert.match(`${diagnostic.message} ${diagnostic.hint ?? ""} ${diagnostic.details ?? ""}`, fragment, code);
    assert.ok(diagnostic.hint !== undefined || severity === "warning" || code === "PXSDKUIANIM1004", `${code} has a hint`);
    assert.equal(diagnostic.path, path);
  };
  check(scene({animations: machine({initial: "a", states: {a: {next: {to: "nowhere", atEnd: true}}}})}, [logo]),
    "PXSDKUIANIM1011", /nowhere[\s\S]*"a"/u);
  check(scene({}, [jsx(Group, {name: "Logo", animate: fadeIn(-200)})]), "PXSDKUIANIM1001", /negative[\s\S]*nodes\[1\]\.animate/u);
  check(scene({}, [jsx(Group, {name: "Logo", animate: fadeIn("fast" as never)})]), "PXSDKUIANIM1001", /400ms/u);
  check(scene({}, [jsx(Group, {name: "Logo", animate: fadeIn({ease: "outCubic" as never})})]), "PXSDKUIANIM1002", /easeOut/u);
  check(scene({animations: stateMachine({initial: "a", states: {a: {}, lonely: {}}})}, [logo]),
    "PXSDKUIANIM1012", /lonely[\s\S]*goTo\("lonely"\)/u, "warning");
  assert.equal(compile(scene({animations: stateMachine({initial: "a", states: {a: {}, lonely: {}}})}, [logo])).valid, true);
  check(scene({animations: stateMachine({initial: "a", states: {a: {play: {Lgo: fadeIn()}}}})}, [logo]),
    "PXSDKUIANIM1005", /Lgo/u);
  check(scene({animations: stateMachine({initial: "a", states: {a: {play: {Logo: fadeIn()}}}})},
    [logo, jsx(Group, {name: "Logo"})]), "PXSDKUIANIM1006", /2 nodes/u);
  check(scene({}, [jsx(Group, {name: "Logo", animate: [fadeIn(), fadeOut()]})]), "PXSDKUIANIM1007", /opacity/u);
  check(scene({}, [jsx(Group, {name: "Logo", animate: [fadeIn(), pulse()]})]), "PXSDKUIANIM1008", /state of its own/u);
  check(scene({animations: machine({initial: "b", states: {a: {}}})}, [logo]), "PXSDKUIANIM1010", /"b"[\s\S]*"a"/u);
  check(scene({animations: machine({initial: "a", states: {a: {next: {after: 100, on: "x", to: "a"}}}})}, [logo]),
    "PXSDKUIANIM1014", /after with on/u);
  check(scene({animations: machine({initial: "a", states: {a: {next: {to: "a"}}}})}, [logo]), "PXSDKUIANIM1014", /no reason/u);
  check(scene({animations: stateMachine({initial: "a", states: {a: {play: {Logo: pulse()}, next: "a"}}})}, [logo]),
    "PXSDKUIANIM1017", /never ends/u);
  check(scene({animations: stateMachine({initial: "a", states: {
    a: {next: [{after: 100, to: "b"}, {after: 200, to: "b"}]}, b: {}}})}, [logo]), "PXSDKUIANIM1019", /second after/u);
  check(scene({animations: {clips: [], stateMachine: {entryStateId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b16",
    parameters: [], states: [], transitions: []}}}, [jsx(Group, {name: "Logo", animate: fadeIn()})]),
  "PXSDKUIANIM1018", /stateMachine/u);
  check(scene({}, [jsx(Button, {name: "B", text: "B", states: {hovered: {scale: 1.1}} as never})]),
    "PXSDKUIANIM1020", /hover, pressed or focus/u);
  check(scene({}, [jsx(Button, {name: "B", text: "B", on: {click: goTo("x")} as never})]), "PXSDKUIANIM1031", /clicked/u);
  check(scene({}, [jsx(Group, {name: "G", on: {activated: wait(1)}})]), "PXSDKUIANIM1031", /on this node/u);
  check(scene({animations: stateMachine({initial: "a", states: {a: {}}})}, [jsx(Button, {name: "B", text: "B",
    on: {clicked: goTo("b")}})]), "PXSDKUIANIM1032", /"b"[\s\S]*"a"/u);
  check(scene({animations: stateMachine({initial: "a", states: {a: {}}})}, [jsx(Button, {name: "B", text: "B",
    on: {clicked: fire("skip")}})]), "PXSDKUIANIM1033", /on: "skip"/u);
  check(scene({animations: stateMachine({initial: "a", params: {mood: 0}, states: {a: {}}})}, [jsx(Button,
    {name: "B", text: "B", on: {clicked: setParam("mood", true)}})]), "PXSDKUIANIM1033", /number/u);
  check(scene({behaviorTriggers: [{id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b99", nodeId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b98",
    signal: "clicked", entryNodeId: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b97", reentry: "allow"}]},
  [jsx(Button, {id: "5b1f0c3e-7a4d-4e2a-9c1b-2f6d8e9a0b98", name: "B", text: "B", on: {clicked: wait(1)}})]),
  "PXSDKUIANIM1040", /behaviorTriggers/u);
  const component = compileJsxUi(jsx(Component, {name: "Card", width: 100, height: 100,
    children: jsx(Group, {name: "Card", animate: fadeIn()})}), {path, kind: "component"});
  assert.equal(component.valid, false);
  find(component.diagnostics, "PXSDKUIANIM1050");
});

test("TypeScript catches unknown states and curves before the compiler runs", () => {
  const machine = stateMachine({
    initial: "a",
    states: {
      a: {next: {after: 100, to: "b"}},
      // @ts-expect-error `to` must name a declared state
      b: {next: {on: "back", to: "c"}},
    },
  });
  // @ts-expect-error eases are a fixed set
  const curve = fadeIn({ease: "outCubic"});
  // @ts-expect-error interaction states are idle, hover, pressed and focus
  const states = Button({name: "B", text: "B", states: {hovered: {scale: 1}}});
  void [machine, curve, states];
});
