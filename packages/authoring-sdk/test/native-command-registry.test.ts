import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";

import {applyStoryIdentityMap, compileStory, createStoryPortraitIndex, externalizeStoryIds, parseStory,
  storyCommandSchema} from "../src/index.js";
import type {CharacterDocument, StoryCommandParameter, StoryCommandSchema, StoryValueKind} from "../src/index.js";

/**
 * Drift guard between the Story command schema (what compileStory accepts
 * and emits) and the native engine's command registry. The fixture is
 * written by the native PrismatiXVmRegistryTests (--write-manifest), which
 * also checks it against the engine: the built-in commands with their
 * parameter types, and for every Runtime IR operation kind the native
 * command it becomes and where each argument goes.
 *
 * Every built-in Story command is compiled with each of its parameters, and
 * each Runtime IR operation it emits must be one the engine maps, every
 * argument must reach a native argument (the adapter drops anything else)
 * and every value must satisfy the native parameter's type.
 */

interface NativeParameter {
  readonly name: string;
  readonly type: string;
  readonly required: boolean;
  readonly options?: readonly string[];
}
interface NativeCommand {
  readonly id: string;
  readonly allowAdditionalParameters: boolean;
  readonly parameters: readonly NativeParameter[];
}
interface NativeArgument {
  readonly native: string;
  readonly conversion: "copy" | "duration" | "transform";
}
interface NativeMapping {
  readonly kind: string;
  readonly command: string | null;
  readonly when?: Readonly<Record<string, string>>;
  readonly arguments: Readonly<Record<string, NativeArgument | null>>;
}
interface NativeRegistry {
  readonly format: string;
  readonly commands: readonly NativeCommand[];
  readonly runtimeIr: readonly NativeMapping[];
}

const registry = JSON.parse(readFileSync(
  new URL("../../test/fixtures/native-command-registry.json", import.meta.url), "utf8")) as NativeRegistry;
const nativeCommands = new Map(registry.commands.map((command) => [command.id, command]));
const schema = storyCommandSchema();

// A line that is valid without the parameter under test; `{}` is where
// `name=value` goes. Commands with several shapes list one per shape.
const baseLines: Readonly<Record<string, readonly string[]>> = {
  say: ["[say speaker=Aoi text=Hi {}]"],
  narrate: ["[narrate text=Hi {}]"],
  nvl: ["[nvl {}]"],
  "nvl.clear": ["[nvl.clear {}]"],
  adv: ["[adv {}]"],
  credits: ["[credits {}]\nStaff\n# Heading\n[endcredits]"],
  endcredits: ["[credits]\nStaff\n[endcredits]"],
  bg: ["[bg Assets/bg/a.png {}]", "[bg Assets/bg/a.png transition=wipe rule=iris softness=0.2 reverse=true {}]",
    "[bg Assets/bg/a.png transition=fade color=#FFFFFF hold=200ms duration=1s {}]", "[bg Assets/bg/a.png transition=pixellate {}]"],
  image: ["[image cg Assets/bg/a.png {}]"],
  "image.hide": ["[image cg Assets/bg/a.png]\n[image.hide cg {}]"],
  show: ["[show kei {}]", "[show kei left z=1 flip=true transition=fade duration=1s color=#FFFFFF {}]",
    "[show kei transition=wipe rule=iris softness=0.2 {}]"],
  hide: ["[hide kei {}]", "[image cg Assets/bg/a.png]\n[hide image=cg {}]", "[hide kei 800ms {}]",
    "[hide all transition=push-left duration=1s {}]", "[hide kei transition=fade hold=200ms color=#000000 {}]"],
  move: ["[show kei]\n[move kei x=1 {}]", "[show kei]\n[move kei right {}]"],
  face: ["[show aix z1e0000_e0022]\n[face aix e0023 {}]"],
  act: ["[act kei nod {}]", "[image cg Assets/bg/a.png]\n[act image=cg float {}]"],
  camera: ["[camera x=1 {}]", "[camera pan {}]", "[camera push-in {}]"],
  depth: ["[depth bg far {}]", "[depth image=cg 2 {}]"],
  perform: ["[perform impact {}]", "[perform reveal bg {}]"],
  bgm: ["[bgm Assets/bgm/a.ogg {}]", "[bgm Assets/bgm/a.ogg then Assets/bgm/b.ogg loop-start=12.5s loop-end=40s {}]"],
  "bgm.queue": ["[bgm.queue Assets/bgm/a.ogg then Assets/bgm/b.ogg loop-start=1s {}]"],
  "bgm.queue.clear": ["[bgm.queue.clear {}]"], "bgm.next": ["[bgm.next {}]"],
  "bgm.pause": ["[bgm.pause {}]"], "bgm.resume": ["[bgm.resume {}]"],
  arrange: ["[arrange off {}]"],
  direction: ["[direction off {}]"],
  "transition.default": ["[transition.default fade 1s {}]\n[bg Assets/bg/a.png]"],
  "bgm.stop": ["[bgm.stop {}]"],
  se: ["[se Assets/se/a.ogg channel=2 {}]"],
  "se.stop": ["[se.stop {}]"],
  voice: ["[voice Assets/voice/a.ogg {}]"],
  "voice.stop": ["[voice.stop {}]"],
  ambience: ["[ambience Assets/ambience/a.ogg {}]"],
  "ambience.stop": ["[ambience.stop {}]"],
  choice: ["*t\n[choice text=Go goto=t {}]", "*t\n[choice text=Go goto=t if=true {}]",
    "*t\n[choice text=Go goto=t if=true else=disabled {}]",
    // A timed choice needs both; this line carries them.
    "*t\n[choice text=Go goto=t duration=1s default=1 {}]"],
  endchoice: ["*t\n[choice]\n- Go -> t\n[endchoice]"],
  "choice.wait": ["*t\n[choice text=Go goto=t]\n[choice.wait {}]"],
  jump: ["*t\n[jump t {}]"],
  call: ["[call t {}]\n[end]\n*t\n[return]"],
  return: ["[return {}]"],
  end: ["[end {}]"],
  if: ["[var x=1]\n[if x > 0]\nA\n[elseif x > 1]\nB\n[else]\nC\n[endif]"],
  elseif: ["[var x=1]\n[if x > 0]\nA\n[elseif x > 1]\nB\n[endif]"],
  else: ["[var x=1]\n[if x > 0]\nA\n[else]\nC\n[endif]"],
  endif: ["[var x=1]\n[if x > 0]\nA\n[endif]"],
  // One loop serves [while], [endwhile], [break] and [continue].
  while: ["[var x=1]\n[while x < 3]\n[add x 1]\n[if x == 2]\n[continue]\n[endif]\n[break]\n[endwhile]"],
  endwhile: ["[var x=1]\n[while x < 3]\n[add x 1]\n[if x == 2]\n[continue]\n[endif]\n[break]\n[endwhile]"],
  break: ["[var x=1]\n[while x < 3]\n[add x 1]\n[if x == 2]\n[continue]\n[endif]\n[break]\n[endwhile]"],
  continue: ["[var x=1]\n[while x < 3]\n[add x 1]\n[if x == 2]\n[continue]\n[endif]\n[break]\n[endwhile]"],
  chapter: ["[chapter One {}]"],
  wait: ["[wait 500ms {}]"],
  transition: ["[transition {}]", "[transition fade 1s color=#FFFFFF hold=200ms {}]",
    "[transition wipe 1s rule=iris softness=0.2 reverse=true {}]", "[transition wipe 1s rule=Assets/rule/a.png {}]"],
  shake: ["[shake 300ms dir=h {}]"],
  flash: ["[flash {}]"],
  tone: ["[tone gray {}]", "[tone color=#ff9966 {}]"],
  particles: ["[particles snow {}]"],
  mask: ["[mask vignette {}]", "[mask image=Assets/bg/a.png {}]"],
  letterbox: ["[letterbox on {}]"],
  curtain: ["[curtain on {}]"],
  caption: ["[caption Tokyo {}]"],
  effect: ["[effect fade {}]"],
  motion: ["[motion Assets/a.pxmotion {}]"],
  "motion.stop": ["[motion.stop {}]"],
  timeline: ["[timeline Assets/a.pxtimeline {}]"],
  video: ["[video Assets/video/a.mp4 {}]"],
  var: ["[var x=1 {}]"],
  set: ["[var x=1]\n[set x=2 {}]"],
  add: ["[var x=1]\n[add x 2 {}]"],
  input: ["[var name=Aoi]\n[input name {}]"],
  hud: ["[hud true {}]"],
  notice: ["[notice Found the key {}]"],
  ui: ["[ui save {}]"],
  auto: ["[auto on {}]"],
  "skip.stop": ["[skip.stop {}]"],
  "skip.disable": ["[skip.disable {}]"],
  "skip.enable": ["[skip.enable {}]"],
  unlock: ["[unlock cg first {}]"],
  macro: ["[macro greet]\nHi\n[endmacro]\n[greet]"],
  endmacro: ["[macro greet]\nHi\n[endmacro]\n[greet]"],
  // Made by a build from the .pxids.json sidecar (see the compile below), never written.
  id: ["[id pinned]\nHello"],
  "list.add": ["[var x=[]]\n[list.add x \"a\" {}]"], "list.remove": ["[var x=[]]\n[list.remove x \"a\" {}]"],
  "list.clear": ["[var x=[]]\n[list.clear x {}]"],
  "table.set": ["[var x={\"k\":1}]\n[table.set x \"a\" 1 {}]"], "table.add": ["[var x={\"k\":1}]\n[table.add x \"a\" {}]"],
  "table.remove": ["[var x={\"k\":1}]\n[table.remove x \"a\" {}]"], "table.clear": ["[var x={\"k\":1}]\n[table.clear x {}]"],
  local: ["[var x=0]\n[call sub n=2 -> x]\n[end]\n*sub n=0\n[local t=1 {}]\n[return t]"],
  for: ["[var x=[]]\n[for y in x]\n[endfor]"], endfor: ["[var x=[]]\n[for y in x]\n[endfor]"],
};

// Parameters the base lines already write (a second `name=` would be a
// duplicate argument), and ones a line cannot exercise without project
// context.
const notCompiledAlone: Readonly<Record<string, readonly string[]>> = {
  perform: ["name", "who"],
  // A scene target needs the project's story index.
  choice: ["scene", "text", "goto", "duration", "default"], jump: ["scene"], call: ["scene", "target", "goto"],
  // Written as the block, expression or assignment itself.
  if: ["condition"], elseif: ["condition"], while: ["condition"], chapter: ["title"],
  // clamp needs min or max beside it.
  var: ["type", "scope", "clamp", "catalog"], set: ["name", "value"], macro: ["name"], id: ["value"],
  say: ["speaker", "text"], narrate: ["text"],
  hide: ["image", "character", "color", "hold", "rule", "softness", "reverse"], move: ["character", "x"],
  face: ["character", "face", "color", "hold", "rule", "softness", "reverse"],
  // Style arguments go with a style other than the default dissolve; the
  // lines above write them with one.
  bg: ["color", "hold", "rule", "softness", "reverse"], show: ["color", "hold", "rule", "softness", "reverse"],
  transition: ["color", "hold", "rule", "softness", "reverse", "style"], "transition.default": ["style", "color", "hold", "rule", "softness", "reverse"],
  "bgm.queue": ["asset"], bgm: ["asset"],
  act: ["character", "preset", "image"], camera: ["x", "value", "move"], depth: ["target", "value", "image"], se: ["channel"],
  shake: ["dir"], input: ["var"],
  "list.add": ["name", "value"], "list.remove": ["name", "value"], "list.clear": ["name"],
  "table.set": ["name", "key", "value"], "table.add": ["name", "key", "amount"],
  "table.remove": ["name", "key"], "table.clear": ["name"], for: ["loop"], local: ["type"],
  return: ["value"],
  // Written by place: the kind, the words, the look.
  particles: ["kind"], mask: ["kind", "image"], caption: ["text"], notice: ["text"], tone: ["mode", "color"],
  letterbox: ["mode"], curtain: ["mode"],
};

// [face] needs a layered portrait character (as in story-face.test.ts).
function uuid(n: number): string {
  return `00000000-0000-4000-8000-${String(n).padStart(12, "0")}`;
}
const faceCombos = [["z1e0000", "e0022"], ["z1e0000", "e0023"]] as const;
const faceCharacter: CharacterDocument = {
  format: "PrismatiXCharacter", schemaRevision: 1, id: uuid(1), displayName: "Aix", aliases: ["aix"],
  defaultExpressionId: uuid(100),
  expressions: faceCombos.map(([body, face], index) => ({id: uuid(100 + index), name: `Aix ${body}_${face}`,
    aliases: [`${body}_${face}`], assetId: uuid(200 + index)})),
};
const faceContext = {
  characters: [faceCharacter],
  resourceAssets: faceCombos.map(([body, face], index) => ({id: uuid(200 + index),
    source: `Assets/Portraits/aix/${body}_${face}.pxportrait`, kind: "character"})),
  portraits: createStoryPortraitIndex(Object.fromEntries(faceCombos.map(([body, face]) =>
    [`Assets/Portraits/aix/${body}_${face}.pxportrait`, {format: "PrismatiXLayeredPortrait" as const, schemaRevision: 1 as const,
      width: 1920, height: 1080, layers: [
        {path: `Assets/fg/aix/${body}.png`, x: 0, y: 0, width: 10, height: 10, opacity: 255, role: "base" as const},
        {path: `Assets/fg/aix/${face}.png`, x: 0, y: 0, width: 4, height: 4, opacity: 255, role: "expression" as const},
      ]}]))),
};

function sampleValue(kind: StoryValueKind): string | undefined {
  switch (kind.type) {
    case "duration": return `${Math.min(Math.max(500, kind.minMs), kind.maxMs)}ms`;
    case "number": {
      const low = kind.min === undefined ? 1 : kind.min + (kind.exclusiveMin === true ? 0.5 : 0);
      return String(kind.max === undefined ? low : Math.min(low, kind.max));
    }
    case "integer": {
      let value = kind.min === undefined ? 1 : kind.min;
      while (kind.excluded?.includes(value) === true) value += 1;
      return String(kind.max === undefined ? value : Math.min(value, kind.max));
    }
    case "boolean": return "true";
    case "enum": case "ease": case "position": return kind.values[0];
    case "color": return "ffffff";
    case "asset": return `Assets/${kind.category}/a.${kind.category === "video" ? "mp4"
      : ["bg", "rule", "sprite"].includes(kind.category) ? "png" : "ogg"}`;
    case "resource": return `Assets/a${kind.extensions[0] ?? ".bin"}`;
    case "character": return "kei";
    case "expression": return "smile";
    case "imageLayer": return "cg";
    case "label": return "t";
    case "text": return "Words";
    case "identifier": return "pinned";
    case "vec2": return "1,2";
    case "route": return "save";
    case "variable": return "x";
    default: return undefined;
  }
}

function linesFor(command: StoryCommandSchema): {parameter?: string; source: string}[] {
  const bases = baseLines[command.name];
  assert.ok(bases !== undefined, `no sample line for [${command.name}]: add one to baseLines`);
  const lines: {parameter?: string; source: string}[] = bases.map((base) => ({source: base.replace("{}", "")}));
  for (const parameter of command.parameters) {
    if (notCompiledAlone[command.name]?.includes(parameter.name) === true) continue;
    // Written only without its name; the command's own sample lines carry it.
    if (parameter.positionalOnly === true) continue;
    const value = sampleValue(parameter.kind);
    if (value === undefined) continue;
    const base = bases.find((line) => accepts(command, parameter, line)) ?? bases[0]!;
    lines.push({parameter: parameter.name, source: base.replace("{}", `${parameter.name}=${value}`)});
  }
  return lines;
}

// A base line that already names an argument the parameter conflicts with
// cannot carry it.
function accepts(command: StoryCommandSchema, parameter: StoryCommandParameter, line: string): boolean {
  const own = new RegExp(`\\[${command.name.replace(".", "\\.")}([^\\]]*)\\]`, "u").exec(line)?.[1] ?? "";
  const conflicts = parameter.conflicts ?? [];
  const positional = own.trim().split(/\s+/u).filter((word) => word !== "" && word !== "{}" && !word.includes("="));
  if (conflicts.includes("character") && positional.length > 0 && command.name !== "camera") return false;
  if (parameter.requires?.includes("image") === true && !own.includes("image=")) return false;
  if (command.name === "choice" && parameter.requires?.some((name) => !own.includes(`${name}=`)) === true)
    return false;
  if (conflicts.some((name) => own.includes(`${name}=`))) return false;
  if (command.name === "camera" && parameter.name === "value") return !own.includes("x=");
  // target= and amount= go with a named move.
  if (command.name === "camera" && parameter.requires?.includes("move") === true) return own.includes("push-in");
  return true;
}

function mappingFor(kind: string, args: Readonly<Record<string, string>>): NativeMapping | undefined {
  const candidates = registry.runtimeIr.filter((entry) => entry.kind === kind);
  const selected = candidates.find((entry) => entry.when !== undefined &&
    Object.entries(entry.when).every(([name, value]) =>
      value === "*" ? (args[name] ?? "") !== "" : args[name] === value));
  return selected ?? candidates.find((entry) => entry.when === undefined);
}

function milliseconds(value: string): string {
  const match = /^(\d+(?:\.\d*)?|\.\d+)(ms|s)?$/u.exec(value);
  if (match === null) return value;
  return String(Math.floor(Number(match[1]) * (match[2] === "s" ? 1000 : 1)));
}

// CommandRegistry::Validate for a string argument (StringMatchesType).
function satisfies(value: string, parameter: NativeParameter): boolean {
  if (value === "") return !parameter.required && ["string", "resource", "any"].includes(parameter.type);
  if (parameter.options !== undefined && !parameter.options.includes(value)) return false;
  switch (parameter.type) {
    case "integer": return /^-?\d+$/u.test(value);
    case "number": return /^[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?$/u.test(value) && Number.isFinite(Number(value));
    case "boolean": return ["true", "false", "1", "0", "yes", "no"].includes(value);
    default: return true;
  }
}

test("the native command registry fixture is the engine's", () => {
  assert.equal(registry.format, "PrismatiXNativeCommandRegistry");
  assert.ok(registry.commands.length > 50);
  for (const mapping of registry.runtimeIr) {
    if (mapping.command !== null) assert.ok(nativeCommands.has(mapping.command), mapping.command);
  }
});

test("every Story command compiles to Runtime IR the engine maps without dropping arguments", () => {
  const drift: string[] = [];
  let operations = 0;
  for (const command of schema) {
    if (command.extension === true) continue;
    for (const line of linesFor(command)) {
      const label = `[${command.name}${line.parameter === undefined ? "" : ` ${line.parameter}=`}]`;
      const moved = command.name === "id" ? externalizeStoryIds(`${line.source}\n`, {path: "Story/drift.pxstory"}) : undefined;
      const document = moved === undefined ? parseStory(`${line.source}\n`, "Story/drift.pxstory")
        : applyStoryIdentityMap(parseStory(moved.source!, "Story/drift.pxstory"), moved.map!);
      const result = compileStory(document, {documentId: "drift", ...(command.name === "face" ? faceContext : {})});
      if (!result.valid || result.runtimeIr === undefined) {
        drift.push(`${label} does not compile: ${result.diagnostics.map((item) => item.message).join("; ")}`);
        continue;
      }
      for (const operation of result.runtimeIr.operations) {
        ++operations;
        const mapping = mappingFor(operation.kind, operation.arguments);
        if (mapping === undefined) {
          drift.push(`${label} emits Runtime IR kind '${operation.kind}', which the engine does not map`);
          continue;
        }
        const native = mapping.command === null ? undefined : nativeCommands.get(mapping.command);
        for (const [name, value] of Object.entries(operation.arguments)) {
          if (!(name in mapping.arguments)) {
            drift.push(`${label} emits ${operation.kind}.${name}, which the engine's adapter drops`);
            continue;
          }
          const target = mapping.arguments[name];
          if (target === null || target === undefined || native === undefined || target.conversion === "transform") continue;
          const parameter = native.parameters.find((item) => item.name === target.native);
          if (parameter === undefined) {
            if (!native.allowAdditionalParameters)
              drift.push(`${label}: ${operation.kind}.${name} becomes ${native.id}.${target.native}, which the engine rejects`);
            continue;
          }
          const passed = target.conversion === "duration" ? milliseconds(value) : value;
          if (!satisfies(passed, parameter))
            drift.push(`${label}: ${operation.kind}.${name}=${value} becomes ${native.id}.${target.native}=${passed}, not a valid ${parameter.type}`);
        }
      }
    }
  }
  assert.ok(operations > 100, `only ${operations} operations compiled`);
  assert.deepEqual(drift, []);
});
