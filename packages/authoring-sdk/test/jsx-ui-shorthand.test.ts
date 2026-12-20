import assert from "node:assert/strict";
import test from "node:test";

import {Button, Control, Group, Image, Radio, RichTextLabel, Scene, Slider, Text, TextureButton, Toggle, compileJsxUi,
  parseUiCondition, validateDocument} from "../src/index.js";
import {jsx, jsxs, type UiElement} from "../src/jsx-runtime.js";

function compiled(children: readonly UiElement[]) {
  const result = compileJsxUi(jsx(Scene, {name: "Shorthand", width: 640, height: 360,
    children: jsxs(Group, {name: "Root", fill: true, children})}));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  return (name: string) => result.value!.nodes.find((node) => node.name === name)!;
}

test("TextureButton skin derives state images and explicit paths win", () => {
  const node = compiled([
    jsx(TextureButton, {name: "Plain", skin: "Assets/UI/save/bt_save",
      position: [0, 0], size: [96, 47], action: "save.open"}),
    jsx(TextureButton, {name: "Full", position: [0, 50], size: [96, 47],
      skin: {base: "Assets/UI/mw/bt_auto", states: ["hover", "pressed", "disabled"], extension: ".webp"},
      disabledPath: "Assets/UI/mw/locked.webp", action: "mode.auto"}),
  ]);
  const plain = node("Plain").runtimeProperties;
  assert.equal(plain.normalPath, "Assets/UI/save/bt_save-normal.png");
  assert.equal(plain.hoverPath, "Assets/UI/save/bt_save-hover.png");
  assert.equal(plain.pressedPath, "Assets/UI/save/bt_save-hover.png");
  assert.equal("disabledPath" in plain, false);
  const full = node("Full").runtimeProperties;
  assert.equal(full.pressedPath, "Assets/UI/mw/bt_auto-pressed.webp");
  assert.equal(full.disabledPath, "Assets/UI/mw/locked.webp");
  assert.equal("skin" in full, false);
});

test("a leading ! in bind shorthand applies the Not formatter", () => {
  const node = compiled([jsx(TextureButton, {name: "Page", skin: "Assets/UI/page",
    position: [0, 0], size: [41, 47], action: "saveLoad.error.dismiss",
    bind: {enabled: "!saveLoad.page1", visible: "saveLoad.visible"}})]);
  assert.deepEqual(node("Page").bindings, {
    enabled: {path: "saveLoad.page1", formatter: "Not"},
    visible: {path: "saveLoad.visible"},
  });
});

test("Slider is a typed native control with skin and range props", () => {
  const node = compiled([jsx(Slider, {name: "Master", position: [919, 213], size: [400, 18],
    minimum: 0, maximum: 100, step: 1, railPath: "Assets/UI/rail.png",
    railHoverPath: "Assets/UI/rail-hover.png", knobPath: "Assets/UI/knob.png",
    railHeight: 18, knobSize: 20, accessibilityLabel: "Master volume"})]);
  const slider = node("Master");
  assert.equal(slider.runtimeType, "Slider");
  assert.equal(slider.accessibilityRole, "slider");
  assert.deepEqual(slider.runtimeProperties, {minimum: 0, maximum: 100, step: 1,
    railPath: "Assets/UI/rail.png", railHoverPath: "Assets/UI/rail-hover.png",
    knobPath: "Assets/UI/knob.png", railHeight: 18, knobSize: 20});
  assert.equal(slider.layout.sizeRule, "fixed");
});

test("Text font and letterSpacing lower to Label runtime properties", () => {
  const node = compiled([jsx(Text, {name: "Value", text: "100", position: [0, 0], size: [90, 32],
    fontSize: 19, font: "Assets/Fonts/Number.otf", letterSpacing: 4.5})]);
  const label = node("Value").runtimeProperties;
  assert.equal(label.fontPath, "Assets/Fonts/Number.otf");
  assert.equal(label.letterSpacing, 4.5);
  assert.equal("font" in label, false);
});

test("minFontSize, textOverflow and maxLines lower to runtime properties of text and buttons, checked", () => {
  const node = compiled([
    jsx(Text, {name: "Chapter", position: [0, 0], size: [280, 42], fontSize: 32, minFontSize: 20,
      textOverflow: "ellipsis", maxLines: 1}),
    jsx(RichTextLabel, {name: "Rich", position: [0, 50], size: [280, 42], minFontSize: 14, textOverflow: "clip"}),
    jsx(Button, {name: "Start", text: "はじめから", position: [0, 100], size: [200, 40], minFontSize: 12,
      textOverflow: "ellipsis", maxLines: 1, action: "game.start"}),
    jsx(TextureButton, {name: "Skin", text: "Load", skin: "Assets/UI/load", position: [0, 150], size: [200, 40],
      maxLines: 2, action: "load.open"}),
    jsx(Text, {name: "Plain", position: [0, 200], size: [280, 42]}),
  ]);
  assert.deepEqual([node("Chapter").runtimeProperties.minFontSize, node("Chapter").runtimeProperties.textOverflow,
    node("Chapter").runtimeProperties.maxLines], [20, "ellipsis", 1]);
  assert.equal(node("Rich").runtimeProperties.textOverflow, "clip");
  assert.equal(node("Start").runtimeProperties.minFontSize, 12);
  assert.equal(node("Skin").runtimeProperties.maxLines, 2);
  for (const key of ["minFontSize", "textOverflow", "maxLines"])
    assert.equal(key in node("Plain").runtimeProperties, false);
  assert.throws(() => jsx(Text, {name: "Bad", textOverflow: "fade" as "clip"}), /textOverflow must be "clip" or "ellipsis"/);
  assert.throws(() => jsx(Button, {name: "Bad", minFontSize: 12.5}), /minFontSize must be a whole number/);
  assert.throws(() => jsx(Text, {name: "Bad", maxLines: 65}), /maxLines must be a whole number from 0 to 64/);
});

test("keepColor lowers to a Label and RichTextLabel runtime property, and only when given", () => {
  const node = compiled([
    jsx(Text, {name: "Speaker", position: [0, 0], size: [280, 42], keepColor: true}),
    jsx(RichTextLabel, {name: "Name", position: [0, 50], size: [280, 42], keepColor: false}),
    jsx(Text, {name: "Plain", position: [0, 100], size: [280, 42]}),
  ]);
  assert.equal(node("Speaker").runtimeProperties.keepColor, true);
  assert.equal(node("Name").runtimeProperties.keepColor, false);
  assert.equal("keepColor" in node("Plain").runtimeProperties, false);
});

test("clipping, show/hide transitions and Slider option lower to runtime properties", () => {
  const node = compiled([
    jsx(Group, {name: "Panel", fill: true, clipContent: true, linearTransition: true,
      showTransition: {seconds: 0.2, offset: [0, -50]}, hideTransition: {seconds: 0.15}}),
    jsx(Slider, {name: "TextSpeed", position: [0, 0], size: [400, 18], option: "mspeed"}),
  ]);
  assert.deepEqual(node("Panel").runtimeProperties, {clipContent: true,
    showTransitionSeconds: 0.2, showOffsetX: 0, showOffsetY: -50,
    hideTransitionSeconds: 0.15, linearTransition: true});
  assert.equal(node("TextSpeed").runtimeProperties.optionKey, "mspeed");
});

test("a transition offset may set one axis and leave the Runtime default of the other", () => {
  const node = compiled([
    jsx(Group, {name: "Across", position: [0, 0], size: [10, 10],
      showTransition: {seconds: 0.3, offset: {x: 40}}, hideTransition: {seconds: 0.2, offset: {y: 12}}}),
    jsx(Group, {name: "Both", position: [0, 0], size: [10, 10],
      showTransition: {seconds: 0.3, offset: {x: 5, y: -6}}}),
    jsx(Group, {name: "Neither", position: [0, 0], size: [10, 10],
      showTransition: {seconds: 0.3, offset: {}}}),
  ]);
  // No showOffsetY: the Runtime keeps its 8px rise for the vertical axis.
  assert.deepEqual(node("Across").runtimeProperties, {showTransitionSeconds: 0.3, showOffsetX: 40,
    hideTransitionSeconds: 0.2, hideOffsetY: 12});
  assert.deepEqual(node("Both").runtimeProperties, {showTransitionSeconds: 0.3,
    showOffsetX: 5, showOffsetY: -6});
  assert.deepEqual(node("Neither").runtimeProperties, {showTransitionSeconds: 0.3});
});

test("delay, wipe, scale, fade, stagger, hover and list item transitions lower to runtime properties", () => {
  const node = compiled([
    jsx(Group, {name: "Menu", position: [0, 0], size: [10, 10], stagger: 0.06, hoverScale: 1.04,
      showTransition: {seconds: 0.4, delay: 0.2, wipe: "left", scale: 0.9, fade: false, ease: "cubic"},
      hideTransition: {seconds: 0.2, wipe: "right", scale: 1.1}}),
    jsx(Control, {name: "Slots", kind: "grid", runtimeType: "GridView", position: [0, 0], size: [10, 10],
      stagger: 0.08, itemHoverScale: 1.03,
      itemShowTransition: {seconds: 0.5, wipe: "left", offset: [0, 0], ease: "cubic", delay: 0.1}}),
  ]);
  assert.deepEqual(node("Menu").runtimeProperties, {showTransitionSeconds: 0.4, showTransitionEase: "cubic",
    showDelaySeconds: 0.2, showWipe: "left", showScale: 0.9, showFade: false,
    hideTransitionSeconds: 0.2, hideWipe: "right", hideScale: 1.1, staggerSeconds: 0.06, hoverScale: 1.04});
  assert.deepEqual(node("Slots").runtimeProperties, {staggerSeconds: 0.08, itemShowTransitionSeconds: 0.5,
    itemShowOffsetX: 0, itemShowOffsetY: 0, itemShowTransitionEase: "cubic", itemShowDelaySeconds: 0.1,
    itemShowWipe: "left", itemHoverScale: 1.03});
});

test("showSound and hideSound lower to runtime properties and are checked", () => {
  const node = compiled([
    jsx(Group, {name: "Screen", position: [0, 0], size: [10, 10],
      showSound: {path: "Assets/Audio/se/open.ogg", delay: 1.5}}),
    jsx(Group, {name: "Card", position: [0, 0], size: [10, 10],
      showSound: {variants: ["Assets/Audio/se/a.ogg", "Assets/Audio/se/b.ogg"], volume: 0.6},
      hideSound: {path: "Assets/Audio/se/close.ogg", volume: 0}}),
  ]);
  assert.deepEqual(node("Screen").runtimeProperties, {showSoundPath: "Assets/Audio/se/open.ogg",
    showSoundDelaySeconds: 1.5});
  assert.deepEqual(node("Card").runtimeProperties, {
    showSoundVariants: ["Assets/Audio/se/a.ogg", "Assets/Audio/se/b.ogg"], showSoundVolume: 0.6,
    hideSoundPath: "Assets/Audio/se/close.ogg", hideSoundVolume: 0});
  const group = (showSound: unknown) => jsx(Group, {name: "Bad", position: [0, 0], size: [10, 10],
    showSound: showSound as string});
  assert.throws(() => group({path: "Assets/Audio/se/open.ogg", volume: 1.5}), /Bad's showSound volume/u);
  assert.throws(() => group({volume: 0.5}), /needs a path or variants/u);
  assert.throws(() => group(""), /must be a file path/u);
  assert.throws(() => group({variants: ["Assets/Audio/se/a.ogg", ""]}), /variants must be file paths/u);
  assert.throws(() => group({path: "Assets/Audio/se/open.ogg", delay: 11}), /delay must be between 0 and 10/u);
  assert.throws(() => jsx(Group, {name: "Bad", position: [0, 0], size: [10, 10],
    hideSound: {path: "Assets/Audio/se/close.ogg", delay: 1}}), /has no delay/u);
  const raw = compileJsxUi(jsx(Scene, {name: "Raw", width: 640, height: 360,
    children: jsx(Group, {name: "Root", fill: true, runtimeProperties: {showSoundPath: "Assets/Audio/se/open.ogg"}})}));
  assert.ok(raw.diagnostics.some((item) => item.code === "PXSDKJSX1100" && /showSound=/u.test(item.message)));
});

test("runtimeProperties with a typed prop, Control sliders and skin-shaped paths are linted", () => {
  const result = compileJsxUi(jsx(Scene, {name: "Lint", width: 640, height: 360,
    children: jsxs(Group, {name: "Root", fill: true, children: [
      jsx(Group, {name: "Clip", fill: true, runtimeProperties: {clipContent: true, custom: 1}}),
      jsx(TextureButton, {name: "Save", position: [0, 0], size: [96, 47],
        normalPath: "Assets/UI/bt_save-normal.png", hoverPath: "Assets/UI/bt_save-hover.png",
        runtimeProperties: {activateSoundPath: "Assets/se/ok.ogg"}}),
      jsx(TextureButton, {name: "Skinned", skin: "Assets/UI/bt_load", position: [0, 50], size: [96, 47]}),
    ]})}));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.deepEqual(result.diagnostics.map(({severity, code, details}) => [severity, code, details]), [
    ["warning", "PXSDKJSX1100", "nodes[1].runtimeProperties.clipContent"],
    ["warning", "PXSDKJSX1102", "nodes[2].runtimeProperties.normalPath"],
    ["warning", "PXSDKJSX1100", "nodes[2].runtimeProperties.activateSoundPath"],
  ]);
  const control = compileJsxUi(jsx(Scene, {name: "Slider", width: 640, height: 360,
    children: jsx(Control, {name: "Volume", runtimeType: "Slider", position: [0, 0], size: [200, 20]})}));
  assert.deepEqual(control.diagnostics.map(({code}) => code), ["PXSDKJSX1101"]);
});

test("visibleWhen and enabledWhen bind without one bind object replacing another", () => {
  const node = compiled([jsx(TextureButton, {name: "Gallery", skin: "Assets/UI/bt_extra",
    position: [0, 0], size: [128, 48], action: "extra.open",
    visibleWhen: "title.visible", enabledWhen: "!profileFlags.locked"})]);
  assert.deepEqual(node("Gallery").bindings, {
    visible: {path: "title.visible"},
    enabled: {path: "profileFlags.locked", formatter: "Not"},
  });
  const both = compileJsxUi(jsx(Scene, {name: "Both", width: 64, height: 64,
    children: jsx(Text, {name: "Twice", text: "", visibleWhen: "a", bind: {visible: "b"}})}));
  assert.equal(both.valid, false);
  assert.match(both.diagnostics[0]?.details ?? "", /visibleWhen and a visible binding/u);
});

test("visibleWhen and enabledWhen compare numbers: with a number, with another path, in any spelling", () => {
  const node = compiled([jsx(TextureButton, {name: "Buy", skin: "Assets/UI/bt_buy", position: [0, 0], size: [128, 48],
    action: "shop.buy", visibleWhen: "vars.coins > 0", enabledWhen: "vars.coins >= vars.price"}),
  jsx(Text, {name: "Low", text: "", visibleWhen: "vars.hp ≤ -2.5"}),
  jsx(Text, {name: "Exact", text: "", bind: {visible: "vars.level = 3"}})]);
  assert.deepEqual(node("Buy").bindings, {
    visible: {path: "vars.coins", compare: {op: ">", value: 0}},
    enabled: {path: "vars.coins", compare: {op: ">=", path: "vars.price"}},
  });
  assert.deepEqual(node("Low").bindings.visible, {path: "vars.hp", compare: {op: "<=", value: -2.5}});
  assert.deepEqual(node("Exact").bindings.visible, {path: "vars.level", compare: {op: "==", value: 3}});
  assert.deepEqual(parseUiCondition("!flag"), {path: "flag", formatter: "Not"});
  assert.throws(() => parseUiCondition("vars.a > three apples"), /neither a number nor a path/u);
  // The compiled document is a valid UI document.
  const result = compileJsxUi(jsx(Scene, {name: "Valid", width: 64, height: 64,
    children: jsx(Text, {name: "Gate", text: "", visibleWhen: "vars.coins != 0"})}));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  assert.equal(validateDocument("ui", result.value).valid, true);
  const both = {...result.value!, nodes: result.value!.nodes.map((item) => item.name !== "Gate" ? item
    : {...item, bindings: {visible: {path: "vars.coins", compare: {op: ">", value: 0, path: "vars.price"}}}})};
  assert.equal(validateDocument("ui", both).valid, false, "a value or a path, not both");
});

test("a TextureButton tooltip shows beside the button while hover.<name> is true", () => {
  const node = compiled([jsx(TextureButton, {name: "Save", skin: "Assets/UI/mw/bt_save",
    position: [780, 776], size: [96, 47], action: "save.open",
    tooltip: jsx(Text, {name: "SaveHelp", text: "Save", position: [-100, -45], size: [300, 40]})})]);
  const group = node("SaveGroup");
  assert.deepEqual([group.layout.x, group.layout.y, group.layout.width, group.layout.height],
    [780, 776, 96, 47]);
  assert.equal(group.runtimeProperties.mouseFilter, "Ignore");
  assert.equal(node("Save").parentId, group.id);
  assert.deepEqual(node("SaveTooltip").bindings, {visible: {path: "hover.Save"}});
  assert.equal(node("SaveHelp").parentId, node("SaveTooltip").id);
});

test("Toggle and Radio lower to state buttons bound to options or UI data", () => {
  const node = compiled([
    jsx(Toggle, {name: "DockLock", option: "dock", position: [1864, 783], size: [41, 38],
      on: "Assets/UI/mw/bt_lock", off: {base: "Assets/UI/mw/bt_unlock", states: ["hover"]}}),
    jsx(Toggle, {name: "MuteBGM", checked: "settings.muted.bgm", action: "set.mute.bgm",
      position: [0, 0], size: [80, 32], on: "Assets/UI/muted", off: "Assets/UI/unmuted"}),
    jsx(Radio, {name: "FontSerif", option: "font", value: 2, position: [900, 300], size: [34, 34],
      skin: "Assets/UI/radio", selected: "Assets/UI/radio-on"}),
  ]);
  assert.deepEqual([node("DockLock").layout.x, node("DockLock").layout.width], [1864, 41]);
  assert.deepEqual(node("DockLockOff").bindings, {visible: {path: "options.dock.is1", formatter: "Not"}});
  assert.deepEqual(node("DockLockOff").onClick, {id: "option.set", arguments: {argument: "dock=1"}});
  assert.deepEqual(node("DockLockOn").bindings, {visible: {path: "options.dock.is1"}});
  assert.deepEqual(node("DockLockOn").onClick, {id: "option.set", arguments: {argument: "dock=0"}});
  assert.equal(node("DockLockOn").accessibilityRole, "checkbox");
  assert.deepEqual(node("MuteBGMOn").onClick, {id: "set.mute.bgm", arguments: {}});
  assert.deepEqual(node("MuteBGMOff").bindings, {visible: {path: "settings.muted.bgm", formatter: "Not"}});
  assert.deepEqual(node("FontSerifButton").onClick, {id: "option.set", arguments: {argument: "font=2"}});
  assert.deepEqual(node("FontSerifSelected").bindings, {visible: {path: "options.font.is2"}});
  assert.equal(node("FontSerifSelected").onClick, undefined);
  assert.equal(node("FontSerifSelected").runtimeProperties.normalPath, "Assets/UI/radio-on-normal.png");
});

test("typed action builders produce the Player's action ids and argument keys", async () => {
  const {actions} = await import("../src/index.js");
  assert.deepEqual(actions.save.slot("$key"), {id: "save.slot", arguments: {slot: "$key"}});
  assert.deepEqual(actions.load.slot(3), {id: "load.slot", arguments: {slot: 3}});
  assert.deepEqual(actions.option.set("dock", 0), {id: "option.set", arguments: {argument: "dock=0"}});
  assert.deepEqual(actions.setting.volume("bgm", 80), {id: "set.bgm.value", arguments: {value: 80}});
  assert.deepEqual(actions.screen.close, {id: "overlay.close", arguments: {}});
  assert.throws(() => actions.option.set("bad key", 1), /option.set/u);
  assert.throws(() => actions.save.slot(-1), /slot/u);
  const node = compiled([jsx(TextureButton, {name: "Quick", skin: "Assets/UI/qsave",
    position: [0, 0], size: [96, 47], action: actions.save.quick})]);
  assert.deepEqual(node("Quick").onClick, {id: "save.quick", arguments: {}});
});

test("Image region selects an atlas cell", () => {
  const node = compiled([jsx(Image, {name: "VoicePortrait", path: "Assets/conf/char.png",
    region: [208, 192, 208, 96], position: [0, 0], size: [208, 96], scaleMode: "Original"})]);
  assert.deepEqual(node("VoicePortrait").runtimeProperties.region,
    {type: "rect", x: 208, y: 192, width: 208, height: 96});
  assert.throws(() => jsx(Image, {name: "Bad", path: "a.png", region: [0, 0, -1, 4]}), /non-negative/u);
});

test("slice draws an Image or a TextureButton's states as a nine-slice", () => {
  const node = compiled([
    jsx(Image, {name: "Frame", path: "Assets/UI/frame.png", slice: [48, 40, 48, 56], sliceScale: 0.5,
      sliceCenter: false, opacity: 0.8, position: [0, 0], size: [600, 200]}),
    jsx(Image, {name: "Even", path: "Assets/UI/panel.png", slice: 24, position: [0, 0], size: [200, 200]}),
    jsx(TextureButton, {name: "Choice", skin: "Assets/UI/choice", slice: [40, 0, 40, 0], sliceScale: 0.5,
      text: "Go", position: [0, 220], size: [900, 80], action: "mode.auto"}),
  ]);
  const frame = node("Frame");
  assert.equal(frame.runtimeType, "NinePatchRect");
  assert.deepEqual(frame.runtimeProperties.patchMargins, {type: "rect", x: 48, y: 40, width: 48, height: 56});
  assert.equal(frame.runtimeProperties.patchScale, 0.5);
  assert.equal(frame.runtimeProperties.drawCenter, false);
  assert.equal(frame.runtimeProperties.path, "Assets/UI/frame.png");
  assert.equal(frame.appearance?.opacity, 0.8);
  assert.equal("scaleMode" in frame.runtimeProperties, false);
  assert.deepEqual(node("Even").runtimeProperties.patchMargins, {type: "rect", x: 24, y: 24, width: 24, height: 24});
  assert.equal("patchScale" in node("Even").runtimeProperties, false);
  const choice = node("Choice");
  assert.equal(choice.runtimeType, "TextureButton");
  assert.deepEqual(choice.runtimeProperties.patchMargins, {type: "rect", x: 40, y: 0, width: 40, height: 0});
  assert.equal(choice.runtimeProperties.patchScale, 0.5);
  assert.equal(choice.runtimeProperties.normalPath, "Assets/UI/choice-normal.png");
  assert.throws(() => jsx(Image, {name: "NoPath", slice: 8}), /slice needs a path/u);
  assert.throws(() => jsx(Image, {name: "Fit", path: "a.png", slice: 8, scaleMode: "Fit"}), /no region, scaleMode/u);
  assert.throws(() => jsx(Image, {name: "Neg", path: "a.png", slice: [1, 2, -3, 4]}), /non-negative/u);
  assert.throws(() => jsx(Image, {name: "Tiny", path: "a.png", slice: 4, sliceScale: 0}), /between 0.01 and 16/u);
  assert.throws(() => jsx(Image, {name: "Lonely", path: "a.png", sliceScale: 0.5}), /need slice/u);
  assert.throws(() => jsx(TextureButton, {name: "Lonely", skin: "a", sliceScale: 0.5}), /sliceScale needs slice/u);
  assert.throws(() => jsx(TextureButton, {name: "Fit", skin: "a", slice: 4, scaleMode: "Fit"}), /no scaleMode/u);
});

test("contentPadding insets a button caption as the runtime contentPadding rect", () => {
  const node = compiled([
    jsx(TextureButton, {name: "Shadowed", skin: "Assets/UI/choice", contentPadding: [0, 0, 0, 8],
      text: "Go", position: [0, 0], size: [400, 80], action: "mode.auto"}),
    jsx(Button, {name: "Even", contentPadding: 12, text: "Back", position: [0, 100], size: [200, 60], action: "mode.auto"}),
    jsx(Button, {name: "Plain", text: "Plain", position: [0, 200], size: [200, 60], action: "mode.auto"}),
  ]);
  assert.deepEqual(node("Shadowed").runtimeProperties.contentPadding, {type: "rect", x: 0, y: 0, width: 0, height: 8});
  assert.deepEqual(node("Even").runtimeProperties.contentPadding, {type: "rect", x: 12, y: 12, width: 12, height: 12});
  assert.equal("contentPadding" in node("Plain").runtimeProperties, false);
  assert.throws(() => jsx(Button, {name: "Neg", contentPadding: [0, -1, 0, 0]}), /contentPadding needs/u);
  assert.throws(() => jsx(TextureButton, {name: "Huge", skin: "a", contentPadding: 4096}), /from 0 to 2048/u);
  assert.throws(() => jsx(Button, {name: "Three", contentPadding: [1, 2, 3] as unknown as [number, number, number, number]}), /\[left, top, right, bottom\]/u);
});

test("ItemsPlaced choiceLayout lowers to the choice properties the Player reads", async () => {
  const {ItemsPlaced, Group} = await import("../src/index.js");
  const result = compileJsxUi(jsx(Scene, {name: "HUD", width: 1920, height: 1080,
    children: jsx(ItemsPlaced, {name: "ChoiceList", size: [1920, 1080],
      items: {path: "dialogue.choices", key: "key", placement: "rect"},
      choiceLayout: {area: [0, 497, 1920, 86], pitch: 60, rows: {2: [-1, 1], 3: [-1.5, 0, 1.5]}},
      children: jsx(Group, {name: "ChoiceTemplate", size: [1920, 86]})})}), {kind: "scene"});
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const list = result.value!.nodes.find((node) => node.name === "ChoiceList")!;
  assert.deepEqual(list.runtimeProperties, {
    choiceArea: {type: "rect", x: 0, y: 497, width: 1920, height: 86},
    choicePitch: 60, choiceRows: "2:-1,1;3:-1.5,0,1.5"});
  assert.throws(() => ItemsPlaced({name: "Bad", items: {path: "dialogue.choices", key: "key",
    placement: "rect"}, choiceLayout: {area: [0, 0, 100, 10], rows: {2: [0]}}}), /row 2 needs 2/u);
});

test("a list item's text templates fill in its fields; a bare textKey there is still refused", async () => {
  const {ItemsPlaced, Group, Text} = await import("../src/index.js");
  const screen = (child: ReturnType<typeof jsx>) => compileJsxUi(jsx(Scene, {name: "Tabs", width: 1920, height: 1080,
    children: jsx(ItemsPlaced, {name: "Tabs", size: [400, 600], items: {path: "ext.tips.categories", key: "key",
      placement: "rect"}, children: jsx(Group, {name: "Tab", size: [400, 60], children: child})})}), {kind: "scene"});
  const counted = screen(jsx(Text, {name: "Count", size: [100, 60], template: "{item.open} / {item.total}"}));
  assert.equal(counted.valid, true, JSON.stringify(counted.diagnostics));
  const localised = screen(jsx(Text, {name: "New", size: [100, 60], template: "NEW", textKey: "ext.tips.new"}));
  assert.equal(localised.valid, true, JSON.stringify(localised.diagnostics));
  assert.deepEqual(localised.value!.nodes.find((node) => node.name === "New")!.bindings.text,
    {template: "NEW", path: "strings.ext.tips.new"});
  const bare = screen(jsx(Text, {name: "Bare", size: [100, 60], text: "NEW", textKey: "ext.tips.new"}));
  assert.ok(bare.diagnostics.some((item) => item.code === "PXSDKUI1193"), JSON.stringify(bare.diagnostics));
});

test("a prop no lowering uses is reported instead of silently ignored", () => {
  const result = compileJsxUi(jsx(Scene, {name: "Unused", width: 640, height: 360,
    children: jsx(Group, {name: "Root", fill: true, fontt: "x"} as never)}));
  assert.deepEqual(result.diagnostics.map(({code, details}) => [code, details]),
    [["PXSDKJSX1103", "nodes[0].fontt"]]);
});

test("style box decoration lowers to canonical appearance fields", () => {
  const result = compileJsxUi(jsx(Scene, {name: "Box", width: 640, height: 360,
    children: jsx(Group, {name: "Card", fill: true, style: {gradient: ["#FFFFFFCC", "#EEF2FCB3"],
      radius: 22, border: [1.5, "#FFFFFFF0"], shadow: {color: "#00000033", blur: 26, y: 8}}})}));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const card = result.value!.nodes.find((node) => node.name === "Card")!;
  assert.deepEqual(card.appearance, {backgroundColor: "#FFFFFFCC", gradientColor: "#EEF2FCB3",
    cornerRadius: 22, borderWidth: 1.5, borderColor: "#FFFFFFF0", shadowColor: "#00000033",
    shadowBlur: 26, shadowOffsetX: 0, shadowOffsetY: 8});
});

test("Text effects lower to the Label's flat runtime properties", () => {
  const node = compiled([
    jsx(Text, {name: "Name", text: "Shirone", position: [0, 0], size: [200, 40], fontSize: 30,
      outlineSize: 12, textShadow: {color: "#00000080", blur: 2.5},
      textGradient: ["#FFFFFF", "#FFC6D6"], bold: true, italic: true}),
    jsx(RichTextLabel, {name: "Line", text: "Hello", position: [0, 50], size: [400, 40],
      textShadow: {color: "#102030", x: -1, y: 3}, textGradient: ["#FFFFFF", "#000000FF", "horizontal"],
      bold: 1.5, italic: -8}),
    jsx(Text, {name: "Off", text: "Plain", position: [0, 100], size: [200, 40], bold: false, italic: false}),
  ]);
  assert.deepEqual(node("Name").runtimeProperties, {fontSize: 30, outlineSize: 12,
    textShadowColor: {type: "color", value: "#00000080"}, textShadowOffsetX: 2, textShadowOffsetY: 2,
    textShadowBlur: 2.5, textGradientFrom: {type: "color", value: "#FFFFFF"},
    textGradientTo: {type: "color", value: "#FFC6D6"}, textGradientDirection: "vertical",
    fauxBold: -1, fauxItalic: 12});
  const line = node("Line").runtimeProperties;
  assert.equal(line.textShadowOffsetX, -1);
  assert.equal(line.textShadowOffsetY, 3);
  assert.equal(line.textGradientDirection, "horizontal");
  assert.equal(line.fauxBold, 1.5);
  assert.equal(line.fauxItalic, -8);
  assert.equal("bold" in line || "italic" in line || "textShadow" in line, false);
  assert.deepEqual(node("Off").runtimeProperties, {fauxBold: 0, fauxItalic: 0});
});

test("bad text effect values throw where the Text is written", () => {
  for (const props of [{outlineSize: 13}, {textShadow: {color: "black"}}, {textShadow: {color: "#000000", blur: 9}},
    {textShadow: {color: "#000000", spread: 1}}, {textGradient: ["#FFFFFF"]},
    {textGradient: ["#FFFFFF", "#000000", "diagonal"]}, {textGradient: ["#FFF", "#000000"]},
    {bold: 5}, {bold: Number.NaN}, {italic: 21}])
    assert.throws(() => jsx(Text, {name: "T", text: "x", position: [0, 0], size: [10, 10], ...props}),
      /^TypeError: Text (outlineSize|textShadow|textGradient|bold|italic)/u, JSON.stringify(props));
});

test("runtimeProperties text effects point at the typed props", () => {
  const result = compileJsxUi(jsx(Scene, {name: "Lint", width: 640, height: 360,
    children: jsx(Text, {name: "T", text: "x", position: [0, 0], size: [10, 10],
      runtimeProperties: {fauxItalic: 12}})}));
  assert.ok(result.diagnostics.some((item) => item.code === "PXSDKJSX1100" && item.message.includes("italic=")));
});
