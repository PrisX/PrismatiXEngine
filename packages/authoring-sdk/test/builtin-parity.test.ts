// The capability table: every built-in Story command, its parameters, and
// what an extension uses to do the same on the public facade
// (@prisx/prismatix-runtime's createPrismatiXContext()). The policy is that
// a built-in takes no path an extension cannot take; where one still does,
// the row says so ("partial" or "gap") and docs/extensions.md lists it.
//
// The test fails when a built-in command or parameter appears that the table
// does not list (say whether the facade has it, and where it does not, add
// the gap to the docs), when a facade member it names does not exist, and
// when the docs' table does not say the same.
//
// Two rows are proven by playing them, not only listed: [bg] and [bgm] re-
// expressed on the facade leave the same game (ctest
// PrismatiX.Player.FacadeBuiltinsJourney, scripts/test-facade-builtins-journey.mjs).
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {dirname, join} from "node:path";
import test from "node:test";
import {fileURLToPath} from "node:url";

import {storyCommandSchema} from "../src/index.js";

interface Row {
  readonly command: string;
  readonly parameters: readonly string[];
  /** facade: the members do it; partial: they do part, `gap` is the rest; gap: none do; language: JavaScript's own (control flow, declarations). */
  readonly kind: "facade" | "partial" | "gap" | "language";
  readonly members: readonly string[];
  readonly gap?: string;
}

const table: readonly Row[] = [
  {"command": "say", "parameters": ["speaker", "text", "character"], "kind": "facade", "members": ["ctx.session.say"]},
  {"command": "narrate", "parameters": ["text"], "kind": "facade", "members": ["ctx.session.say"]},
  {"command": "nvl", "parameters": [], "kind": "gap", "members": [], "gap": "switching the message window to NVL"},
  {"command": "nvl.clear", "parameters": [], "kind": "gap", "members": [], "gap": "clearing the NVL page"},
  {"command": "adv", "parameters": [], "kind": "gap", "members": [], "gap": "switching the message window back to ADV"},
  {"command": "credits", "parameters": ["duration", "skippable", "size", "color", "font"], "kind": "partial", "members": ["ctx.ui.showModal", "ctx.time.wait"], "gap": "the stock staff roll: an extension brings its own screen"},
  {"command": "endcredits", "parameters": [], "kind": "partial", "members": ["ctx.ui.closeModal"], "gap": "the stock staff roll"},
  {"command": "bg", "parameters": ["asset", "transition", "duration", "color", "hold", "rule", "softness", "reverse", "x", "y", "zoom", "rotate", "anchor", "ease", "from-x", "from-y", "from-zoom"], "kind": "partial", "members": ["ctx.stage.background", "ctx.stage.backgroundWipe"], "gap": "transitions other than a fade or a rule wipe (color, hold, reverse) and the background's framing (x, y, zoom, rotate, anchor, from-*)"},
  {"command": "image", "parameters": ["name", "asset", "duration", "z", "x", "y", "zoom", "rotate", "anchor", "alpha", "ease", "from-x", "from-y", "from-zoom", "from-alpha"], "kind": "partial", "members": ["ctx.stage.layer", "ctx.stage.animate"], "gap": "the timed fade in (duration) and from-* starting values"},
  {"command": "image.hide", "parameters": ["name", "duration"], "kind": "partial", "members": ["ctx.stage.clearLayer"], "gap": "the timed fade out (duration)"},
  {"command": "show", "parameters": ["character", "expression", "position", "z", "flip", "transition", "duration", "color", "hold", "rule", "softness", "reverse", "x", "y", "scale", "rotate", "asset"], "kind": "partial", "members": ["ctx.stage.character", "ctx.stage.transform"], "gap": "an expression or position by name (the extension passes the image path and a slot), flip, and transitions other than a fade"},
  {"command": "hide", "parameters": ["character", "transition", "duration", "color", "hold", "rule", "softness", "reverse", "image"], "kind": "partial", "members": ["ctx.stage.clearCharacter"], "gap": "transitions other than a fade"},
  {"command": "arrange", "parameters": ["mode"], "kind": "partial", "members": ["ctx.stage.moveCharacter"], "gap": "arranging every character on stage at once"},
  {"command": "direction", "parameters": ["mode", "focus", "camera", "motion"], "kind": "gap", "members": [], "gap": "the stage direction modes (focus, camera follow)"},
  {"command": "move", "parameters": ["character", "position", "x", "y", "scale", "rotate", "duration", "ease", "wait"], "kind": "partial", "members": ["ctx.stage.moveCharacter", "ctx.stage.animate"], "gap": "a position by name and waiting for the move"},
  {"command": "face", "parameters": ["character", "face", "transition", "duration", "color", "hold", "rule", "softness", "reverse"], "kind": "partial", "members": ["ctx.stage.character"], "gap": "changing a character's expression by name, with a transition"},
  {"command": "act", "parameters": ["character", "preset", "size", "duration", "loop", "ease", "image"], "kind": "partial", "members": ["ctx.stage.animate"], "gap": "the act presets (preset)"},
  {"command": "camera", "parameters": ["move", "target", "amount", "x", "y", "zoom", "rotate", "focus", "blur", "sway", "image", "duration", "ease", "wait", "value"], "kind": "partial", "members": ["ctx.stage.cameraTo", "ctx.stage.cameraMove", "ctx.time.wait"], "gap": "a camera preset by name (value)"},
  {"command": "depth", "parameters": ["target", "value", "duration", "ease", "wait", "image"], "kind": "facade", "members": ["ctx.stage.depth", "ctx.time.wait"]},
  {"command": "perform", "parameters": ["name", "who", "wait"], "kind": "partial", "members": ["ctx.stage.cameraMove", "ctx.stage.cameraTo", "ctx.stage.shake", "ctx.stage.screenEffect", "ctx.time.wait"], "gap": "the steps' own gaps (a looping flash, the stock mask kinds and letterbox bars by name)"},
  {"command": "bgm", "parameters": ["asset", "fade", "loop", "loop-start", "loop-end", "volume"], "kind": "partial", "members": ["ctx.audio.playBGM", "ctx.audio.play"], "gap": "loop points (loop-start, loop-end) and a volume per track"},
  {"command": "bgm.queue", "parameters": ["asset", "loop", "loop-start", "loop-end"], "kind": "gap", "members": [], "gap": "the music queue"},
  {"command": "bgm.queue.clear", "parameters": [], "kind": "gap", "members": [], "gap": "the music queue"},
  {"command": "bgm.next", "parameters": ["fade"], "kind": "gap", "members": [], "gap": "the music queue"},
  {"command": "bgm.pause", "parameters": [], "kind": "partial", "members": ["ctx.audio.play", "ctx.audio.from"], "gap": "pausing music the Story's [bgm] started (only a track it played itself, by its handle)"},
  {"command": "bgm.resume", "parameters": [], "kind": "partial", "members": ["ctx.audio.play", "ctx.audio.from"], "gap": "resuming music the Story's [bgm] started (only a track it played itself, by its handle)"},
  {"command": "bgm.stop", "parameters": ["duration"], "kind": "facade", "members": ["ctx.audio.stopBGM"]},
  {"command": "se", "parameters": ["asset", "channel", "loop", "fade", "volume"], "kind": "partial", "members": ["ctx.audio.playSE", "ctx.audio.play"], "gap": "a channel to stop by name (channel)"},
  {"command": "se.stop", "parameters": ["duration", "channel"], "kind": "partial", "members": ["ctx.audio.from"], "gap": "stopping sounds the Story's [se] started (only one it played itself, by its handle)"},
  {"command": "voice", "parameters": ["asset", "volume"], "kind": "facade", "members": ["ctx.audio.playVoice"]},
  {"command": "voice.stop", "parameters": [], "kind": "facade", "members": ["ctx.audio.stopVoice"]},
  {"command": "ambience", "parameters": ["asset", "fade", "loop", "loop-start", "loop-end", "volume"], "kind": "partial", "members": ["ctx.audio.playAmbience"], "gap": "loop points (loop-start, loop-end) and a volume per track"},
  {"command": "ambience.stop", "parameters": ["duration"], "kind": "facade", "members": ["ctx.audio.stopAmbience"]},
  {"command": "choice", "parameters": ["text", "goto", "scene", "if", "else", "reason", "duration", "default"], "kind": "partial", "members": ["ctx.ui.prompt", "ctx.session.choices", "ctx.session.selectChoice"], "gap": "adding options to the Story's own choice menu (an extension asks on its own screen)"},
  {"command": "endchoice", "parameters": [], "kind": "language", "members": []},
  {"command": "choice.wait", "parameters": [], "kind": "partial", "members": ["ctx.session.observeChoices"], "gap": "waiting on the Story's choice menu"},
  {"command": "jump", "parameters": ["target", "scene"], "kind": "facade", "members": ["ctx.session.jump"]},
  {"command": "call", "parameters": ["target", "scene"], "kind": "facade", "members": ["ctx.session.call"]},
  {"command": "return", "parameters": ["value"], "kind": "gap", "members": [], "gap": "returning from a call"},
  {"command": "local", "parameters": ["type"], "kind": "language", "members": []},
  {"command": "end", "parameters": [], "kind": "gap", "members": [], "gap": "ending the game"},
  {"command": "if", "parameters": ["condition"], "kind": "language", "members": []},
  {"command": "elseif", "parameters": ["condition"], "kind": "language", "members": []},
  {"command": "else", "parameters": [], "kind": "language", "members": []},
  {"command": "endif", "parameters": [], "kind": "language", "members": []},
  {"command": "while", "parameters": ["condition"], "kind": "language", "members": []},
  {"command": "endwhile", "parameters": [], "kind": "language", "members": []},
  {"command": "break", "parameters": [], "kind": "language", "members": []},
  {"command": "continue", "parameters": [], "kind": "language", "members": []},
  {"command": "for", "parameters": ["loop"], "kind": "language", "members": []},
  {"command": "endfor", "parameters": [], "kind": "language", "members": []},
  {"command": "list.add", "parameters": ["name", "value"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "list.remove", "parameters": ["name", "value"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "list.clear", "parameters": ["name"], "kind": "facade", "members": ["ctx.variables.set"]},
  {"command": "table.set", "parameters": ["name", "key", "value"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "table.add", "parameters": ["name", "key", "amount"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "table.remove", "parameters": ["name", "key"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "table.clear", "parameters": ["name"], "kind": "facade", "members": ["ctx.variables.set"]},
  {"command": "chapter", "parameters": ["title"], "kind": "gap", "members": [], "gap": "setting the chapter title"},
  {"command": "wait", "parameters": ["duration"], "kind": "facade", "members": ["ctx.time.wait"]},
  {"command": "transition", "parameters": ["style", "duration", "color", "hold", "rule", "softness", "reverse", "wait", "effect"], "kind": "partial", "members": ["ctx.effects.play", "ctx.stage.backgroundWipe"], "gap": "a whole-screen transition between two Stage states"},
  {"command": "transition.default", "parameters": ["style", "duration", "color", "hold", "rule", "softness", "reverse"], "kind": "gap", "members": [], "gap": "the default transition"},
  {"command": "shake", "parameters": ["duration", "amplitude", "target", "dir", "count"], "kind": "partial", "members": ["ctx.stage.shake"], "gap": "a target, direction and count"},
  {"command": "flash", "parameters": ["color", "alpha", "duration", "loop"], "kind": "partial", "members": ["ctx.stage.screenEffect"], "gap": "a looping flash (loop)"},
  {"command": "tone", "parameters": ["mode", "color", "amount", "duration"], "kind": "facade", "members": ["ctx.stage.screenEffect", "ctx.stage.clearScreenEffect"]},
  {"command": "particles", "parameters": ["kind", "amount", "wind", "layer", "duration"], "kind": "facade", "members": ["ctx.stage.particles", "ctx.stage.clearParticles"]},
  {"command": "mask", "parameters": ["kind", "image", "amount", "duration"], "kind": "partial", "members": ["ctx.stage.customEffect", "ctx.stage.nodeEffect"], "gap": "the stock mask kinds by name"},
  {"command": "letterbox", "parameters": ["mode", "size", "color", "duration"], "kind": "partial", "members": ["ctx.renderer.upsert"], "gap": "the stock bars: an extension draws its own"},
  {"command": "curtain", "parameters": ["mode", "color", "duration"], "kind": "partial", "members": ["ctx.renderer.upsert"], "gap": "the stock curtain: an extension draws its own"},
  {"command": "caption", "parameters": ["text", "style", "at", "duration"], "kind": "partial", "members": ["ctx.ui.notify"], "gap": "the stock caption's position and style (at, style)"},
  {"command": "effect", "parameters": ["value", "duration"], "kind": "facade", "members": ["ctx.effects.play"]},
  {"command": "motion", "parameters": ["asset", "await", "speed"], "kind": "facade", "members": ["ctx.animation.load", "ctx.animation.play"]},
  {"command": "motion.stop", "parameters": [], "kind": "facade", "members": ["ctx.animation.cancel"]},
  {"command": "timeline", "parameters": ["timeline", "await", "speed"], "kind": "facade", "members": ["ctx.animation.load", "ctx.animation.play"]},
  {"command": "video", "parameters": ["asset", "skippable"], "kind": "facade", "members": ["ctx.video.play"]},
  {"command": "var", "parameters": ["type", "scope", "min", "max", "clamp", "catalog"], "kind": "language", "members": []},
  {"command": "set", "parameters": ["name", "value"], "kind": "facade", "members": ["ctx.variables.set"]},
  {"command": "add", "parameters": ["name", "amount"], "kind": "facade", "members": ["ctx.variables.get", "ctx.variables.set"]},
  {"command": "input", "parameters": ["var", "prompt", "default", "max"], "kind": "facade", "members": ["ctx.ui.prompt"]},
  {"command": "notice", "parameters": ["text", "duration"], "kind": "facade", "members": ["ctx.ui.notify"]},
  {"command": "hud", "parameters": ["visible", "duration"], "kind": "gap", "members": [], "gap": "hiding and showing the HUD"},
  {"command": "ui", "parameters": ["route", "operation"], "kind": "facade", "members": ["ctx.ui.push", "ctx.ui.replace", "ctx.ui.back", "ctx.ui.showModal", "ctx.ui.closeModal"]},
  {"command": "auto", "parameters": ["mode", "speed", "wait", "lock"], "kind": "gap", "members": [], "gap": "turning auto mode on or off, or locking it"},
  {"command": "skip.stop", "parameters": [], "kind": "gap", "members": [], "gap": "stopping skip"},
  {"command": "skip.disable", "parameters": [], "kind": "gap", "members": [], "gap": "disabling skip"},
  {"command": "skip.enable", "parameters": [], "kind": "gap", "members": [], "gap": "enabling skip"},
  {"command": "unlock", "parameters": ["kind", "id"], "kind": "partial", "members": ["ctx.progress.unlockCG", "ctx.progress.unlockScene"], "gap": "unlocking a music room track"},
  {"command": "macro", "parameters": ["name"], "kind": "language", "members": []},
  {"command": "endmacro", "parameters": [], "kind": "language", "members": []},
  {"command": "id", "parameters": ["value"], "kind": "language", "members": []}
];

const repository = join(dirname(fileURLToPath(import.meta.url)), "..", "..", "..", "..");
const read = (path: string) => readFileSync(join(repository, ...path.split("/")), "utf8");

test("every built-in Story command and parameter is in the capability table", () => {
  const schema = storyCommandSchema().map((command) => ({command: command.name,
    parameters: (command.parameters ?? []).map((parameter) => parameter.name)}));
  const listed = new Map(table.map((row) => [row.command, row]));
  for (const {command, parameters} of schema) {
    const row = listed.get(command);
    assert.ok(row, `[${command}] is a built-in the capability table does not list: say what an extension uses to do it`);
    assert.deepEqual([...parameters].sort(), [...row.parameters].sort(),
      `[${command}]'s parameters changed: say whether the facade does what the new one does`);
  }
  assert.deepEqual(table.map((row) => row.command).filter((command) => !schema.some((item) => item.command === command)), [],
    "rows for commands that are no longer built in");
});

test("the capability table names facade members that exist", () => {
  const source = read("runtime-sdk/src/index.ts");
  const context = source.slice(source.indexOf("export interface PrismatiXContext"));
  const block = (namespace: string) => {
    const start = context.indexOf(`\n  readonly ${namespace}: {`);
    if (start < 0) return undefined;
    const end = context.slice(start + 1).search(/\n {2}(?:readonly [a-zA-Z]+: \{|\})/u);
    return context.slice(start, end < 0 ? undefined : start + 1 + end);
  };
  for (const row of table) {
    assert.equal(row.kind === "facade" || row.kind === "partial", row.members.length > 0, `[${row.command}] members`);
    assert.equal(row.kind === "partial" || row.kind === "gap", typeof row.gap === "string" && row.gap.length > 0, `[${row.command}] gap`);
    for (const member of row.members) {
      const [ctx, namespace, name] = member.split(".");
      const members = ctx === "ctx" && namespace !== undefined ? block(namespace) : undefined;
      assert.ok(members !== undefined && name !== undefined && new RegExp(`\\n {4}${name}[<(]`, "u").test(members),
        `[${row.command}] names ${member}, which PrismatiXContext does not have`);
    }
  }
});

test("docs/extensions.md shows the same table, and lists every gap", () => {
  const docs = read("docs/extensions.md");
  for (const row of table.filter((item) => item.kind !== "language")) {
    const members = row.members.map((member) => `\`${member}\``).join(", ") || "\u2014";
    assert.ok(docs.includes(`| \`[${row.command}]\` | ${row.kind} | ${members} | ${row.gap ?? ""} |`),
      `docs/extensions.md's capability table has no row for [${row.command}] as ${row.kind}`);
  }
});
