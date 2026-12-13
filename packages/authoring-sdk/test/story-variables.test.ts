import assert from "node:assert/strict";
import test from "node:test";

import {compileProject, compileStory, externalizeStoryIds, parseStory, storyVariableDeclaration, validateDocument} from "../src/index.js";
import type {GameDocument} from "../src/index.js";

const game: GameDocument = {
  format: "PrismatiXGame", schemaRevision: 1,
  variables: [{name: "route", type: "string", default: "common", scope: "session"}],
  gallery: [], unlockables: [],
};

function compile(source: string, withGame = true) {
  return compileStory(parseStory(source, "Story/vars.pxstory"),
    {documentId: "vars", ...(withGame ? {game} : {})});
}

test("[var] declares a typed variable that [set], [add] and [if] can use", () => {
  const result = compile([
    "[var affection=0]", "[var met_aoi=false scope=profile]", "[var ratio=0.5]",
    "[var nickname=naoya type=string]", "[var total=0 type=number]",
    "[add affection 2]", "[set met_aoi=true]", "[set ratio=1.5]", "[set nickname=\"直哉\"]",
    "[if affection > 1]", "yes", "[endif]", "",
  ].join("\n"));
  assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
  const ops = result.runtimeIr!.operations;
  assert.deepEqual(ops.map(({kind}) => kind),
    ["setVariable", "setVariable", "setVariable", "setVariable", "condition", "narration", "endCondition"]);
  assert.deepEqual(ops[1]!.arguments, {name: "met_aoi", value: "true", scope: "profile", type: "boolean"});
  assert.deepEqual(ops[0]!.arguments, {name: "affection", add: "2", scope: "session"});
  // Types are checked as for .pxgame variables, with or without a catalog.
  assert.deepEqual(compile("[var affection=0]\n[set affection=true]\n").diagnostics.map(({code}) => code),
    ["PXSTORY1123"]);
  assert.deepEqual(compile("[var affection=0]\n[set affection=true]\n", false).diagnostics
    .map(({code}) => code), ["PXSTORY1123"]);
  // A default written with a decimal point is a number, for a parameter too.
  assert.deepEqual(compile("[var speed=1.0]\n[set speed=1.5]\n").diagnostics, []);
  assert.deepEqual(compile("[call scale r=1.5]\n[end]\n*scale r=0.0\n[return]\n").diagnostics.map(({code}) => code), []);
});

test("malformed and conflicting declarations are errors", () => {
  const codes = (source: string) => compile(source).diagnostics.map(({code}) => code);
  for (const source of ["[var]", "[var affection]", "[var a=1 b=2]", "[var a=1 scope=world]",
    "[var a=1 type=list]", "[var a=1.5 type=integer]", "[var a=yes type=boolean]",
    "[var a=[true] ]", "[var a={\"k\":null}]", "[var a=[1] type=table]", "[var a=null]"])
    assert.deepEqual(codes(`${source}\n`), ["PXSTORY1250"], source);
  assert.deepEqual(codes("[var route=\"common\"]\n[var route=common]\n"), [],
    "an identical redeclaration is allowed");
  assert.deepEqual(codes("[var route=1]\n"), ["PXSTORY1251"]);
  assert.deepEqual(codes("[var a=1]\n[var a=2]\n"), ["PXSTORY1251"]);
  assert.deepEqual(codes("[var a=1]\n[var a=1 scope=profile]\n"), ["PXSTORY1251"]);
  assert.deepEqual(codes("[macro m]\n[var a=1]\n[endmacro]\n[m]\n"), ["PXSTORY1252"]);
});

test("[var] emits no operation and takes no identity sidecar entry", () => {
  const externalized = externalizeStoryIds("[var affection=0]\nこんにちは。\n");
  assert.equal(externalized.valid, true, JSON.stringify(externalized.diagnostics));
  assert.deepEqual(externalized.map!.entries.map(({kind}) => kind), ["narration"]);
});

test("project builds merge Story declarations into the published game catalog", () => {
  const compiled = compileProject({project: {name: "Vars"}, sourceFiles: {
    "Story/main.pxstory": "[var affection=0]\n[var seen_end=false scope=profile]\n[add affection 1]\nこんにちは。\n",
  }});
  assert.equal(compiled.valid, true, JSON.stringify(compiled.diagnostics));
  const catalog = JSON.parse(compiled.artifact!.files["Content/game.pxgame"]!) as GameDocument;
  assert.deepEqual(catalog.variables, [
    {name: "affection", type: "integer", default: 0, scope: "session"},
    {name: "seen_end", type: "boolean", default: false, scope: "profile"},
  ]);

  // Declarations in several scenes and an explicit .pxgame agree or fail.
  const index = {format: "PrismatiXStoryIndex", schemaRevision: 1, id: "main", entryScene: "a",
    chapters: [{id: "c", title: "C", scenes: ["a", "b"]}],
    scenes: [{id: "a", sources: {"en-US": "Story/a.pxstory"}}, {id: "b", sources: {"en-US": "Story/b.pxstory"}}]};
  const project = {name: "Vars", storyIndex: "Story/story.pxindex", gameCatalog: "Content/game.pxgame"};
  const documents = {"Story/story.pxindex": index, "Content/game.pxgame": game};
  const agreeing = compileProject({project, documents, sourceFiles: {
    "Story/a.pxstory": "[var affection=0]\n[set route=\"a\"]\n[jump scene=b]\n",
    "Story/b.pxstory": "[var affection=0]\n[add affection 1]\n",
  }});
  assert.equal(agreeing.valid, true, JSON.stringify(agreeing.diagnostics));
  const merged = JSON.parse(agreeing.artifact!.files["Content/game.pxgame"]!) as GameDocument;
  assert.deepEqual(merged.variables.map(({name}) => name), ["route", "affection"]);
  const conflicting = compileProject({project, documents, sourceFiles: {
    "Story/a.pxstory": "[var affection=0]\n[var route=1]\n",
    "Story/b.pxstory": "[var affection=1]\n",
  }});
  const issues = conflicting.diagnostics.filter(({code}) => code === "PXSTORY1251");
  assert.deepEqual(issues.map(({path}) => path), ["Story/a.pxstory", "Story/b.pxstory"]);
  assert.match(issues[1]!.message, /Story\/a\.pxstory:1/u);
  // Without declarations the authored catalog is published unchanged.
  const plain = compileProject({project, documents, sourceFiles: {
    "Story/a.pxstory": "a\n", "Story/b.pxstory": "b\n"}});
  assert.equal(plain.valid, true, JSON.stringify(plain.diagnostics));
  assert.deepEqual(JSON.parse(plain.artifact!.files["Content/game.pxgame"]!), game);
});

test("an unknown variable is reported on its name, so editors can underline it", () => {
  const at = (source: string) => compile(source).diagnostics.map(({code, span}) =>
    [code, span?.start.line, span?.start.column, span?.end.column]);
  assert.deepEqual(at("[set nobody=1]\n"), [["PXSTORY1122", 1, 6, 12]]);
  assert.deepEqual(at("[input var=nobody]\n"), [["PXSTORY1122", 1, 12, 18]]);
  assert.deepEqual(at("[input nobody prompt=\"?\"]\n"), [["PXSTORY1122", 1, 8, 14]]);
  assert.deepEqual(at("[add nobody 1]\n"), [["PXSTORY1122", 1, 6, 12]]);
  // [if], [elseif] and choice conditions point at the name inside the expression.
  assert.deepEqual(at("[if route == \"a\" and nobody > 1]\nx\n[endif]\n"), [["PXSTORY1133", 1, 22, 28]]);
  assert.deepEqual(at("[if if_seen]\nx\n[endif]\n"), [["PXSTORY1133", 1, 5, 12]]);
  assert.deepEqual(at("[if route == \"a\"]\nx\n[elseif nobody]\ny\n[endif]\n"), [["PXSTORY1133", 3, 9, 15]]);
  assert.deepEqual(at("*top\n[choice]\n- 行く -> top if nobody\n[endchoice]\n"), [["PXSTORY1133", 3, 16, 22]]);
});

test("{…} in shown text is a variable or a calculation; anything else is shown as written", () => {
  const issues = (source: string, withGame = true) => compile(source, withGame).diagnostics
    .map(({code, severity, span}) => [code, severity, span?.start.line, span?.start.column, span?.end.column]);
  // One letter off a declared name: a warning on it (L3).
  assert.deepEqual(issues("{route}と{routes}。\n"), [["PXSTORY1253", "warning", 1, 9, 17]]);
  assert.deepEqual(issues("  @hero {rout}さん\n"), [["PXSTORY1253", "warning", 1, 9, 15]]);
  assert.deepEqual(issues("*top\n[choice]\n- {rout}へ -> top\n[endchoice]\n"), [["PXSTORY1253", "warning", 3, 3, 9]]);
  // A name far from any variable is shown as written, without a warning.
  assert.deepEqual(issues("{nobody}\n"), []);
  const text = (source: string) => compile(source).runtimeIr!.operations.at(-1)!.arguments;
  assert.deepEqual(text("{nobody} {{x}\n"), {text: "{{nobody} {{x}"});
  // A declaration in the Story counts; {w=300} is no pause in Story text.
  assert.deepEqual(issues("[var hero=\"\" type=string]\n{hero}{ }{あ}\n", false), []);
  assert.equal(compile("{w=300}\n").diagnostics[0]!.code, "PXSTORY1185");
  assert.equal(compile("{w=300}\n").diagnostics[0]!.hint, "[w 300ms] pauses there; [w] waits for a click");
  // Calculations are compiled to {=N} with the operation's interpolations (L3).
  const shown = text("[var gold=3]\n[var bag=[]]\nGold {gold * 2}, {count(bag)} items, {item(bag, 1)}.\n");
  assert.equal(shown.text, "Gold {=0}, {=1} items, {=2}.");
  assert.deepEqual(JSON.parse(shown.interpolations!).map(({kind}: {kind: string}) => kind), ["binary", "call", "call"]);
  // `{ gold }` is the variable.
  assert.equal(text("[var gold=3]\n{ gold }\n").text, "{gold}");
  // An attempted calculation that does not compile says what to write.
  const hint = (source: string) => compile(source).diagnostics[0]!.hint;
  assert.equal(hint("[var bag=[]]\n{bag[1]}\n"), "{item(bag, 1)}");
  assert.equal(hint("[var bag=[]]\n{bag.count}\n"), "{count(bag)}");
  assert.match(hint("[var count=2]\n{count-x}\n") ?? "", /\{count - x\}/u);
  // Without a catalog (a lone Story) the names cannot be checked.
  assert.deepEqual(issues("{nobody}\n", false), []);
});

test("[set] calculates with the condition grammar and keeps plain values as they were", () => {
  const declarations = "[var gold=10]\n[var bonus=2]\n[var ratio=0.5]\n[var name=\"湊\"]\n" +
    "[var first=\"A\"]\n[var rich=false]\n";
  const ops = (source: string) => {
    const result = compile(declarations + source);
    assert.equal(result.valid, true, JSON.stringify(result.diagnostics));
    return result.runtimeIr!.operations.map(({arguments: args}) => args);
  };
  // Plain values compile exactly as before, spaces or not; text is quoted.
  assert.deepEqual(ops("[set gold=3]\n[set gold = 3]\n[set name=\"common\"]\n[set name=\"a b\"]\n[set rich=true]\n"), [
    {name: "gold", value: "3", scope: "session", type: "integer"},
    {name: "gold", value: "3", scope: "session", type: "integer"},
    {name: "name", value: "common", scope: "session", type: "string"},
    {name: "name", value: "a b", scope: "session", type: "string"},
    {name: "rich", value: "true", scope: "session", type: "boolean"},
  ]);
  // A calculation is an expression in the condition encoding.
  const [sum] = ops("[set gold = gold + bonus * 2]\n");
  assert.deepEqual(JSON.parse(sum!.expression!), {kind: "binary", op: "add",
    left: {kind: "variable", name: "gold"},
    right: {kind: "binary", op: "multiply", left: {kind: "variable", name: "bonus"},
      right: {kind: "literal", value: 2}}});
  assert.equal(sum!.value, undefined);
  assert.equal(sum!.type, "integer");
  // Written without spaces, and strings, booleans and number variables.
  assert.equal(JSON.parse(ops("[set gold=gold+1]\n")[0]!.expression!).op, "add");
  assert.equal(JSON.parse(ops("[set name = first + \"さん\"]\n")[0]!.expression!).op, "add");
  assert.equal(JSON.parse(ops("[set rich = gold >= 100 && !rich]\n")[0]!.expression!).op, "and");
  assert.equal(JSON.parse(ops("[set ratio = gold / 3]\n")[0]!.expression!).op, "divide");
  assert.equal(JSON.parse(ops("[set ratio = gold]\n")[0]!.expression!).kind, "variable");
  assert.equal(JSON.parse(ops("[set gold = round(gold / 3)]\n")[0]!.expression!).kind, "call");
  // `>=` inside unquoted words is not taken for a second assignment.
  assert.equal(JSON.parse(ops("[set rich = gold>=1 && gold>=2]\n")[0]!.expression!).op, "and");
  // [add] is unchanged.
  assert.deepEqual(ops("[add gold -1]\n")[0], {name: "gold", add: "-1", scope: "session"});
});

test("[set] mistakes name the problem and how to fix it", () => {
  const declarations = "[var gold=10]\n[var name=\"湊\"]\n[var rich=false]\n[var first=\"A\"]\n";
  const issues = (source: string) => compile(declarations + source).diagnostics
    .map(({code, severity, hint}) => ({code, severity, hint}));
  const [fraction] = issues("[set gold = gold / 3]\n");
  assert.equal(fraction!.code, "PXSTORY1123");
  assert.match(fraction!.hint!, /round\(gold \/ 3\)/u);
  assert.equal(issues("[set gold = gold / 0]\n")[0]!.code, "PXSTORY1254");
  assert.match(issues("[set gold = gold / 0]\n")[0]!.hint!, /other than 0/u);
  assert.equal(issues("[set rich = gold + 1]\n")[0]!.code, "PXSTORY1123");
  assert.equal(issues("[set gold = nobody + 1]\n")[0]!.code, "PXSTORY1254");
  // `gold-1` is gold minus 1 (no name has a -).
  assert.deepEqual(issues("[set gold = gold-1]\n"), []);
  assert.equal(issues("[set gold = (gold + 1]\n")[0]!.code, "PXSTORY1254");
  assert.equal(issues("[set gold = null]\n")[0]!.code, "PXSTORY1254");
  assert.equal(issues("[set = 3]\n")[0]!.code, "PXSTORY1121");
  // L4: a bare word is a variable to read, never text.
  assert.deepEqual(issues("[set name=first]\n"), []);
  assert.deepEqual(issues("[set name=\"first\"]\n"), []);
  assert.deepEqual(issues("[set name=Hello]\n"), [{code: "PXSTORY1257", severity: "error",
    hint: "Text is written in quotes: [set name=\"Hello\"]"}]);
});

test("random(), chance() and the other functions type-check like operators", () => {
  const issues = (source: string) => compile("[var gold=10]\n[var lucky=false]\n[var ratio=0.5]\n" + source)
    .diagnostics.map(({code, message}) => `${code} ${message}`);
  assert.deepEqual(issues("[set gold = random(1, 6)]\n[set lucky = chance(30)]\n" +
    "[set gold = max(gold - 5, 0)]\n[set ratio = min(ratio, 1)]\n[set gold = abs(gold)]\n" +
    "[set gold = floor(ratio * 10) + ceil(ratio) + round(ratio)]\n[if chance(50) && random(1, 3) == 2]\nx\n[endif]\n"), []);
  for (const [source, expected] of [
    ["[set gold = random(1)]\n", /random\(\) takes 2 values/u],
    ["[set gold = random(6, 1)]\n", /smaller number first/u],
    ["[set gold = random(1, 2.5)]\n", /two whole numbers/u],
    ["[set lucky = chance(150)]\n", /from 0 to 100/u],
    ["[set gold = dice(6)]\n", /Unknown function 'dice'/u],
    ["[set gold = max(gold)]\n", /takes 2 or more values/u],
    ["[set gold = abs(\"x\")]\n", /needs numbers/u],
    ["[set gold = random(1, 6) / 2]\n", /gives number/u],
    ["[if random(1, 6)]\nx\n[endif]\n", /must produce a boolean/u],
  ] as const) {
    const found = issues(source);
    assert.equal(found.length, 1, `${source}: ${found.join("; ")}`);
    assert.match(found[0]!, expected, source);
  }
});

test("[set] keeps empty text, underscore names, and reports leftover words with a precise hint", () => {
  const empty = compile("[var title=\"x\"]\n[set title=]\n");
  assert.equal(empty.valid, true, JSON.stringify(empty.diagnostics));
  assert.deepEqual(empty.runtimeIr!.operations[0]!.arguments, {name: "title", value: "", scope: "session", type: "string"});
  // An untyped Story (no catalog) may set _flag as it always could.
  const untyped = compileStory(parseStory("[set _flag=1]\n", "Story/vars.pxstory"), {documentId: "vars"});
  assert.equal(untyped.valid, true, JSON.stringify(untyped.diagnostics));
  assert.deepEqual(untyped.runtimeIr!.operations[0]!.arguments, {name: "_flag", value: "1"});
  const hint = (source: string) => {
    const found = compile(`[var x=0]\n[var y=0]\n[var title=""]\n${source}\n`).diagnostics;
    assert.equal(found[0]?.code, "PXSTORY1254", JSON.stringify(found));
    return found[0]!.hint!;
  };
  assert.match(hint("[set x=1 y=2]"), /One variable per \[set\]: put \[set y=2\] on its own line/u);
  assert.match(hint("[set x=1 scope=profile]"), /scope belongs on the variable's declaration: \[var x=\.\.\. scope=profile\]/u);
  assert.match(hint("[set title=Hello World]"), /Quote text that has spaces: \[set title="Hello World"\]/u);
});

test("whole-number literals the Player could not hold are compile errors", () => {
  const codes = (source: string) => compile(`[var x=0]\n${source}\n`).diagnostics.map(({code, message}) => `${code} ${message}`);
  assert.match(codes("[set x = 9223372036854775807]")[0]!, /too large/u);
  assert.match(codes("[set x = 9007199254740991 * 9007199254740991]")[0]!, /integer overflow/u);
  assert.deepEqual(codes("[set x = 9007199254740991 - 1]"), []);
});

test("[var] gives a number a range: min and max, and clamp to keep it inside", () => {
  const declared = (source: string) => {
    const diagnostics: import("../src/index.js").AuthoringDiagnostic[] = [];
    const node = parseStory(`${source}\n`, "Story/vars.pxstory").nodes.find((item) => item.kind === "command")!;
    const declaration = storyVariableDeclaration(node, diagnostics);
    return {declaration, codes: diagnostics.map(({code}) => code)};
  };
  const hp = declared("[var 體力=50 min=0 max=100 clamp]").declaration!;
  assert.deepEqual([hp.type, hp.minimum, hp.maximum, hp.clamp], ["integer", 0, 100, true]);
  assert.equal(declared("[var trust=0.5 min=0 max=1]").declaration!.clamp, undefined, "clamp is opt-in");
  assert.equal(declared("[var trust=0.5 min=0 max=1 clamp=false]").declaration!.clamp, undefined);
  for (const source of ["[var name=\"a\" min=0]", "[var hp=5 min=10 max=1]", "[var hp=5 clamp]",
    "[var hp=500 min=0 max=100 clamp]", "[var bag=[] max=3]", "[var hp=5 min=low]"])
    assert.deepEqual(declared(source).codes, ["PXSTORY1250"], source);
  // The same name with another range is a different declaration.
  assert.deepEqual(compile("[var hp=5 min=0 max=10]\n[var hp=5 min=0 max=20]\n").diagnostics.map(({code}) => code),
    ["PXSTORY1251"]);
  assert.deepEqual(compile("[var hp=5 min=0 max=10 clamp]\n[set hp = hp + 1]\n").diagnostics, []);
  // A subroutine's parameter may be named min.
  assert.deepEqual(compile("[call pick min=2]\n[end]\n*pick min=0\n[return]\n").diagnostics.map(({code}) => code), []);
});

test("a list or table names the catalogue its ids are in; the game must have it", () => {
  const withCatalog: GameDocument = {...game, catalogs: {items: {records: [{id: "herb", name: {en: "Herb", ja: "薬草"},
    picture: "Assets/Items/herb.png", fields: {price: 12}}]}}};
  const compileWith = (source: string, document: GameDocument) => compileStory(parseStory(source, "Story/vars.pxstory"),
    {documentId: "vars", game: document});
  assert.deepEqual(compileWith("[var 背包=[] catalog=items]\n[var 數量={} catalog=items]\n", withCatalog).diagnostics, []);
  assert.deepEqual(compileWith("[var 背包=[] catalog=nope]\n", withCatalog).diagnostics.map(({code}) => code), ["PXSTORY1258"]);
  assert.deepEqual(compile("[var gold=0 catalog=items]\n").diagnostics.map(({code}) => code), ["PXSTORY1250"],
    "a number holds no catalogue's ids");
  assert.deepEqual(validateDocument("game", withCatalog).diagnostics, []);
});
