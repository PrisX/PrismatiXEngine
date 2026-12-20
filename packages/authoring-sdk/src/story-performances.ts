import {createHash} from "node:crypto";

import {closestName} from "./player-ui-contract.js";
import {isSafeResourcePath} from "./resources.js";
import {substituteMacroParameters} from "./story-macros.js";
import {normalizeStoryName} from "./story-names.js";
import type {StoryLabels} from "./story-command-schema.js";
import type {AuthoringDiagnostic, StoryArgument, StoryDocument, StoryNode} from "./types.js";

/**
 * Performances (演出): named, reusable timelines of stage commands.
 * `[perform impact koharu]` plays the steps of the performance `impact`, each
 * at its start time, and the Story goes on when the performance is over
 * (`wait=false`: once its last step has started).
 *
 * A step is one Story stage command (`[camera …]`, `[shake …]`, `[flash …]`,
 * …) with its own duration and ease; `%name` in it is a parameter, as in a
 * macro. Expansion happens before compilation, like a macro's: each step is
 * an ordinary operation reporting at the call, steps at the same time start
 * together (their waits are off) and `[wait]`s fill the time between, so a
 * performance is saved, rolled back, skipped (it lands at its end), played in
 * auto mode and under reduced motion exactly as the same commands written out.
 *
 * Stock performances ship with the SDK; a project adds or replaces them with
 * `.pxperform` files (JSON, `"format": "PrismatiXPerformance"`) listed in
 * prismatix.json `storyPerformances`.
 */

export type StoryPerformanceParameterKind = "who" | "number" | "color" | "text";

export interface StoryPerformanceParameter {
  readonly name: string;
  readonly kind: StoryPerformanceParameterKind;
  readonly labels: StoryLabels;
  /** Left out: the parameter is required. "" makes it optional and empty. */
  readonly default?: string;
}

export interface StoryPerformanceStep {
  /** Start time in milliseconds from the start of the performance. */
  readonly at: number;
  /** One Story stage command, `%name` for a parameter. */
  readonly command: string;
}

export interface StoryPerformance {
  readonly name: string;
  readonly labels: StoryLabels;
  readonly description?: StoryLabels;
  readonly parameters: readonly StoryPerformanceParameter[];
  /** Milliseconds from the first step's start to the end of the last one. */
  readonly length: number;
  readonly steps: readonly StoryPerformanceStep[];
  /** The project file that defines it; absent for a stock performance. */
  readonly origin?: string;
}

/** A project's performances on top of the stock ones, built once per build. */
export interface StoryPerformanceLibrary {
  readonly fingerprint: string;
  readonly performances: ReadonlyMap<string, StoryPerformance>;
}

/** Commands a step may be: stage commands that start and do not hold the Story. */
export const storyPerformanceStepCommands = ["camera", "depth", "shake", "flash", "act", "move", "tone", "mask",
  "letterbox", "particles", "se"] as const;
/** Step commands that wait unless told not to. */
const waitingCommands = new Set(["camera", "depth", "move"]);
const maximumLength = 60_000;
const maximumSteps = 64;
const maximumFiles = 64;
const namePattern = /^[a-z][a-z0-9-]*$/u;
const languages = ["zh-TW", "zh-CN", "ja", "en"] as const;

const labels = (zhTW: string, zhCN: string, ja: string, en: string): StoryLabels =>
  ({"zh-TW": zhTW, "zh-CN": zhCN, ja, en});
const who = (required: boolean): StoryPerformanceParameter => ({name: "who", kind: "who",
  labels: labels("對象", "对象", "対象", "Who"), ...(required ? {} : {default: ""})});

/** The performances every project has. Each ends with the frame at rest unless its description says otherwise. */
export const stockStoryPerformances: readonly StoryPerformance[] = [
  {name: "impact", labels: labels("衝擊", "冲击", "衝撃", "Impact"),
    description: labels("震動、閃白，鏡頭猛推再退回", "震动、闪白，镜头猛推再退回", "揺れと白フラッシュ、カメラが寄って戻る",
      "A shake and a white flash; the camera jolts in and settles back"),
    parameters: [who(false)], length: 950, steps: [
      {at: 0, command: "[shake 300ms 8]"},
      {at: 0, command: "[flash color=FFFFFF alpha=0.7 duration=180ms]"},
      {at: 0, command: "[camera push-in %who amount=0.3 duration=120ms ease=outCubic]"},
      {at: 450, command: "[camera pull-back duration=500ms ease=inOutSine]"},
    ]},
  {name: "heartbeat", labels: labels("心跳", "心跳", "鼓動", "Heartbeat"),
    description: labels("畫面隨心跳脈動兩下", "画面随心跳脉动两下", "鼓動に合わせて画面が二度脈打つ",
      "The picture pulses twice, like a heartbeat"),
    parameters: [], length: 900, steps: [
      {at: 0, command: "[camera zoom=1.04 duration=90ms ease=outCubic]"},
      {at: 0, command: "[flash color=8A1020 alpha=0.25 duration=200ms]"},
      {at: 120, command: "[camera zoom=1 duration=160ms ease=inOutSine]"},
      {at: 330, command: "[camera zoom=1.05 duration=90ms ease=outCubic]"},
      {at: 330, command: "[flash color=8A1020 alpha=0.3 duration=220ms]"},
      {at: 450, command: "[camera zoom=1 duration=450ms ease=inOutSine]"},
    ]},
  {name: "reveal", labels: labels("揭示", "揭示", "見せ場", "Reveal"),
    description: labels("由模糊對焦到對象，鏡頭緩緩推近，最後全部清晰", "由模糊对焦到对象，镜头缓缓推近，最后全部清晰",
      "ぼやけた画面から対象にピントが合い、ゆっくり寄って全体がくっきりする",
      "From a blur the focus finds who it names while the camera eases in; then all is sharp"),
    parameters: [who(true)], length: 2400, steps: [
      {at: 0, command: "[camera focus=near blur=1 duration=0]"},
      {at: 200, command: "[camera rack-focus %who duration=1000ms]"},
      {at: 200, command: "[camera push-in %who amount=0.5 duration=1600ms ease=inOutSine]"},
      {at: 1800, command: "[camera blur=0 duration=600ms]"},
    ]},
  {name: "flashback-in", labels: labels("進入回憶", "进入回忆", "回想に入る", "Flashback in"),
    description: labels("閃白後畫面變成回憶的色調與暗角", "闪白后画面变成回忆的色调与暗角",
      "白く光って、回想の色合いと縁取りになる", "A white flash, then the memory tone and edges"),
    parameters: [], length: 600, steps: [
      {at: 0, command: "[flash color=FFFFFF alpha=1 duration=500ms]"},
      {at: 250, command: "[tone memory duration=0]"},
      {at: 250, command: "[mask memory duration=0]"},
    ]},
  {name: "flashback-out", labels: labels("結束回憶", "结束回忆", "回想から戻る", "Flashback out"),
    description: labels("閃白後回到現在", "闪白后回到现在", "白く光って現在に戻る", "A white flash, back to the present"),
    parameters: [], length: 600, steps: [
      {at: 0, command: "[flash color=FFFFFF alpha=1 duration=500ms]"},
      {at: 250, command: "[tone none duration=0]"},
      {at: 250, command: "[mask none duration=0]"},
    ]},
  {name: "tension", labels: labels("緊張推近", "紧张推近", "緊迫の寄り", "Tension push-in"),
    description: labels("鏡頭在手持晃動中緩緩推近，結束後停在近處（之後寫 [camera reset]）",
      "镜头在手持晃动中缓缓推近，结束后停在近处（之后写 [camera reset]）",
      "手持ちの揺れの中でゆっくり寄り、寄ったまま止まる（あとで [camera reset]）",
      "A slow push-in with a handheld sway; it stays close (write [camera reset] after)"),
    parameters: [who(false)], length: 4000, steps: [
      {at: 0, command: "[camera push-in %who amount=0.6 duration=4s ease=inOutSine]"},
      {at: 0, command: "[camera sway amount=0.4 duration=1s]"},
    ]},
];

const stockLibrary: StoryPerformanceLibrary = {fingerprint: "stock",
  performances: new Map(stockStoryPerformances.map((performance) => [performance.name, performance]))};

/** The stock performances, or a project's library: for an editor's picker and preview. */
export function storyPerformanceList(library: StoryPerformanceLibrary = stockLibrary): readonly StoryPerformance[] {
  return [...library.performances.values()];
}

/** Returns a reason when an author-supplied `storyPerformances` value is malformed. */
export function storyPerformanceFilesError(value: unknown): string | undefined {
  if (!Array.isArray(value)) return "storyPerformances must be a list of project files";
  if (value.length > maximumFiles) return `storyPerformances lists at most ${maximumFiles} files`;
  for (const item of value)
    if (typeof item !== "string" || !isSafeResourcePath(item) || !item.endsWith(".pxperform"))
      return "storyPerformances lists .pxperform files inside the project, like \"Story/impact.pxperform\"";
  if (new Set(value).size !== value.length) return "storyPerformances lists a file twice";
  return undefined;
}

const fileIssue = (code: string, message: string, path: string, hint: string): AuthoringDiagnostic =>
  ({severity: "error", code, message, path, hint});

/** Milliseconds from `"1.2s"`, `"300ms"` or a number of milliseconds. */
function milliseconds(value: unknown): number | undefined {
  if (typeof value === "number") return Number.isFinite(value) && value >= 0 ? value : undefined;
  if (typeof value !== "string") return undefined;
  const match = /^(\d+(?:\.\d+)?)(ms|s)$/u.exec(value.trim());
  if (match === null) return undefined;
  const result = Number(match[1]) * (match[2] === "s" ? 1000 : 1);
  return Number.isFinite(result) ? result : undefined;
}

function readLabels(value: unknown): StoryLabels | undefined {
  if (typeof value !== "object" || value === null || Array.isArray(value)) return undefined;
  const record = value as Record<string, unknown>;
  if (!languages.every((language) => typeof record[language] === "string" && record[language] !== "")) return undefined;
  return Object.fromEntries(languages.map((language) => [language, record[language] as string])) as unknown as StoryLabels;
}

/** Reads one `.pxperform` file; every mistake says what to write. */
export function parseStoryPerformance(path: string, source: string): {
  readonly performance?: StoryPerformance;
  readonly diagnostics: readonly AuthoringDiagnostic[];
} {
  const wrong = (message: string, hint: string) =>
    ({diagnostics: [fileIssue("PXSTORY1450", message, path, hint)]});
  let raw: unknown;
  try { raw = JSON.parse(source); } catch {
    return wrong("This performance file is not valid JSON", "Check the commas and quotes, or start again from a stock "
      + "performance in docs/story-reference.md");
  }
  if (typeof raw !== "object" || raw === null || Array.isArray(raw)) return wrong("A performance file holds one object", "{\"format\": \"PrismatiXPerformance\", …}");
  const file = raw as Record<string, unknown>;
  if (file.format !== "PrismatiXPerformance" || file.schemaRevision !== 1)
    return wrong("A performance file starts with its format", "\"format\": \"PrismatiXPerformance\", \"schemaRevision\": 1");
  const known = new Set(["format", "schemaRevision", "name", "labels", "description", "parameters", "length", "steps"]);
  const unknown = Object.keys(file).find((key) => !known.has(key));
  if (unknown !== undefined) return wrong(`A performance has no "${unknown}"`, `Write only ${[...known].join(", ")}`);
  if (typeof file.name !== "string" || !namePattern.test(file.name))
    return wrong("A performance's name is lower-case letters, digits and hyphens", "\"name\": \"door-slam\"");
  const name = file.name;
  const title = readLabels(file.labels);
  if (title === undefined)
    return wrong(`${name}: labels names it in four languages`, "\"labels\": {\"zh-TW\": \"…\", \"zh-CN\": \"…\", \"ja\": \"…\", \"en\": \"…\"}");
  const description = file.description === undefined ? undefined : readLabels(file.description);
  if (file.description !== undefined && description === undefined)
    return wrong(`${name}: description is in the same four languages`, "\"description\": {\"zh-TW\": \"…\", \"zh-CN\": \"…\", \"ja\": \"…\", \"en\": \"…\"}");
  const parameters: StoryPerformanceParameter[] = [];
  for (const item of Array.isArray(file.parameters) ? file.parameters : file.parameters === undefined ? [] : [null]) {
    const record = typeof item === "object" && item !== null && !Array.isArray(item) ? item as Record<string, unknown> : {};
    const kind = record.kind ?? "text";
    const parameterLabels = readLabels(record.labels);
    if (typeof record.name !== "string" || !/^[a-z][a-z0-9]*$/u.test(record.name) ||
        !["who", "number", "color", "text"].includes(kind as string) || parameterLabels === undefined ||
        (record.default !== undefined && typeof record.default !== "string") ||
        parameters.some((parameter) => parameter.name === record.name))
      return wrong(`${name}: each parameter has a name (lower-case letters and digits), a kind and labels`,
        "{\"name\": \"who\", \"kind\": \"who\", \"labels\": {\"zh-TW\": \"對象\", \"zh-CN\": \"对象\", \"ja\": \"対象\", " +
        "\"en\": \"Who\"}, \"default\": \"\"}");
    parameters.push({name: record.name, kind: kind as StoryPerformanceParameterKind, labels: parameterLabels,
      ...(record.default === undefined ? {} : {default: record.default as string})});
  }
  const length = milliseconds(file.length);
  if (length === undefined || length > maximumLength)
    return wrong(`${name}: length is how long it lasts, up to 60s`, "\"length\": \"1.5s\"");
  if (!Array.isArray(file.steps) || file.steps.length === 0 || file.steps.length > maximumSteps)
    return wrong(`${name}: steps lists 1 to ${maximumSteps} commands with their start times`,
      "\"steps\": [{\"at\": \"0ms\", \"do\": \"[shake 300ms 8]\"}]");
  const steps: StoryPerformanceStep[] = [];
  for (const item of file.steps) {
    const record = typeof item === "object" && item !== null && !Array.isArray(item) ? item as Record<string, unknown> : {};
    const at = milliseconds(record.at);
    if (at === undefined || at > length || typeof record.do !== "string")
      return wrong(`${name}: each step has a start time within the length and one command`,
        "{\"at\": \"400ms\", \"do\": \"[camera pull-back 500ms]\"}");
    steps.push({at, command: record.do});
  }
  return {performance: {name, labels: title, ...(description === undefined ? {} : {description}), parameters, length,
    steps, origin: path}, diagnostics: []};
}

/**
 * The stock performances with a project's `.pxperform` files on top (a file
 * may replace a stock one by name). Diagnostics name the file.
 */
export function createStoryPerformanceLibrary(files: readonly {path: string; source: string}[]): {
  readonly library: StoryPerformanceLibrary;
  readonly diagnostics: readonly AuthoringDiagnostic[];
} {
  const diagnostics: AuthoringDiagnostic[] = [];
  const performances = new Map(stockLibrary.performances);
  const defined = new Map<string, string>();
  const fingerprint = createHash("sha256");
  for (const file of files) {
    fingerprint.update(`${file.path}\0${file.source}\0`);
    const read = parseStoryPerformance(file.path, file.source);
    diagnostics.push(...read.diagnostics);
    if (read.performance === undefined) continue;
    const earlier = defined.get(read.performance.name);
    if (earlier !== undefined) {
      diagnostics.push(fileIssue("PXSTORY1450", `${read.performance.name} is also defined in ${earlier}`, file.path,
        "Give one of them another name"));
      continue;
    }
    defined.set(read.performance.name, file.path);
    performances.set(read.performance.name, read.performance);
  }
  return {library: {fingerprint: files.length === 0 ? "stock" : fingerprint.digest("hex"), performances}, diagnostics};
}

function argumentText(argument: StoryArgument): string | undefined {
  const {value} = argument;
  return typeof value === "string" ? value : typeof value === "number" || typeof value === "boolean" ? String(value)
    : argument.raw;
}

function issue(code: string, message: string, node: StoryNode, hint: string): AuthoringDiagnostic {
  return {severity: "error", code, message, path: node.span.path, span: node.span, hint};
}

/**
 * Replaces each `[perform name …]` with its steps and the waits between
 * them. Mistakes in the call report at the call; mistakes in a step report
 * at the call too, naming the performance and the step.
 */
export function expandStoryPerformances(nodes: readonly StoryNode[], options: {
  readonly library?: StoryPerformanceLibrary;
  readonly parse: (text: string, path: string) => StoryDocument;
}): {readonly nodes: readonly StoryNode[]; readonly diagnostics: readonly AuthoringDiagnostic[]} {
  const library = options.library ?? stockLibrary;
  const diagnostics: AuthoringDiagnostic[] = [];
  const output: StoryNode[] = [];
  const names = () => [...library.performances.keys()].join(", ");
  for (const node of nodes) {
    if (node.kind !== "command" || node.name !== "perform") {
      output.push(node);
      continue;
    }
    const args = node.arguments ?? [];
    const named = (name: string) => {
      const found = args.find((argument) => argument.name !== undefined && normalizeStoryName(argument.name) === name);
      return found === undefined ? undefined : argumentText(found);
    };
    const positional = args.filter((argument) => argument.name === undefined).map(argumentText);
    const written = named("name") ?? positional.shift();
    if (written === undefined) {
      diagnostics.push(issue("PXSTORY1451", "perform needs which performance", node, `Write one of ${names()}: [perform impact]`));
      continue;
    }
    const performance = library.performances.get(written.toLowerCase());
    if (performance === undefined) {
      const near = closestName(written.toLowerCase(), [...library.performances.keys()], 3) ??
        [...library.performances.values()].find((item) => Object.values(item.labels).includes(written))?.name;
      const nearest = near === undefined ? undefined : library.performances.get(near);
      diagnostics.push(issue("PXSTORY1451", nearest === undefined ? `${written} is not a performance`
        : `${written} is not a performance; the nearest is “${nearest.labels.en ?? nearest.name}”`, node,
      nearest === undefined ? `Write one of ${names()}` : `[perform ${nearest.name}]`));
      continue;
    }
    const wait = named("wait");
    if (wait !== undefined && wait !== "true" && wait !== "false") {
      diagnostics.push(issue("PXSTORY1452", "perform wait must be true or false", node, `[perform ${performance.name} wait=false]`));
      continue;
    }
    const values = new Map<string, string>();
    const problems: string[] = [];
    let position = 0;
    for (const argument of args) {
      if (argument.name === undefined) continue;
      const key = normalizeStoryName(argument.name);
      if (key === "name" || key === "wait") continue;
      if (!performance.parameters.some((parameter) => parameter.name === key))
        problems.push(`${performance.name} has no ${argument.name}`);
      else values.set(key, argumentText(argument) ?? "");
    }
    for (const value of positional) {
      const parameter = performance.parameters.filter((item) => !values.has(item.name))[position];
      if (parameter === undefined) problems.push(`${performance.name} takes ${performance.parameters.length} value(s); ${value} is one too many`);
      else values.set(parameter.name, value ?? "");
    }
    for (const parameter of performance.parameters)
      if (!values.has(parameter.name)) {
        if (parameter.default !== undefined) values.set(parameter.name, parameter.default);
        else problems.push(`${performance.name} needs ${(parameter.labels.en ?? parameter.name).toLowerCase()} (${parameter.name}=)`);
      }
    if (problems.length > 0) {
      const example = [performance.name, ...performance.parameters.map((parameter) =>
        `${parameter.name}=${values.get(parameter.name) || (parameter.kind === "who" ? "koharu" : "…")}`)].join(" ");
      diagnostics.push(issue("PXSTORY1453", problems.join("; "), node, `[perform ${example}]`));
      continue;
    }
    // Steps in start order; the same start, in the order written.
    const steps = performance.steps.map((step, index) => ({...step, index}))
      .sort((left, right) => left.at - right.at || left.index - right.index);
    const lines: string[] = [];
    let clock = 0;
    let failed = false;
    for (const step of steps) {
      if (step.at > clock) lines.push(`[wait ${Math.round(step.at - clock)}ms]`);
      clock = Math.max(clock, step.at);
      const text = substituteMacroParameters(step.command, values).trim();
      const parsed = options.parse(text, node.span.path);
      const inner = parsed.nodes[0];
      const where = `in performance ${performance.name}${performance.origin === undefined ? "" : ` (${performance.origin})`}, ` +
        `step at ${step.at}ms`;
      if (parsed.nodes.length !== 1 || inner?.kind !== "command" ||
          !(storyPerformanceStepCommands as readonly string[]).includes(inner.name ?? "")) {
        diagnostics.push({...issue("PXSTORY1454", `${where} is not one stage command`, node,
          `A step is one of ${storyPerformanceStepCommands.map((name) => `[${name}]`).join(", ")}`), details: text});
        failed = true;
        break;
      }
      const ownWait = inner.arguments?.find((argument) => argument.name === "wait");
      if (ownWait !== undefined) {
        diagnostics.push({...issue("PXSTORY1454", `${where}: a step never waits; the performance keeps the time`, node,
          "Take wait= out of the step; give the next step a later start"), details: text});
        failed = true;
        break;
      }
      lines.push(waitingCommands.has(inner.name!) ? `${text.slice(0, -1).trimEnd()} wait=false]` : text);
    }
    if (failed) continue;
    if (wait !== "false" && performance.length > clock) lines.push(`[wait ${Math.round(performance.length - clock)}ms]`);
    const base = node.externalSourceId ?? node.id;
    const origin = `performance ${performance.name}${performance.origin === undefined ? "" : ` (${performance.origin})`}`;
    const parsed = options.parse(lines.join("\n"), node.span.path);
    for (const diagnostic of parsed.diagnostics)
      diagnostics.push({...diagnostic, path: node.span.path, span: node.span,
        details: [`in ${origin}`, diagnostic.details].filter((part) => part !== undefined).join(": ")});
    parsed.nodes.forEach((inner, index) => {
      const id = `${base}/p${index}`;
      output.push({...inner, id, externalSourceId: id, span: node.span, macroOrigin: origin,
        ...(inner.arguments === undefined ? {} : {arguments: inner.arguments.map((argument) => ({...argument, span: node.span}))}),
        ...(node.macroFrames === undefined ? {} : {macroFrames: node.macroFrames}),
        ...(node.choiceBody === undefined ? {} : {choiceBody: node.choiceBody})});
    });
  }
  return {nodes: output, diagnostics};
}

/** One `[perform name]` in a Story: where the name is written, to replace it. */
export interface StoryPerformanceUse {
  readonly path: string;
  /** 1-based line and column of the name. */
  readonly line: number;
  readonly column: number;
  /** UTF-16 offset of the name in the file, and its length as written. */
  readonly offset: number;
  readonly length: number;
}

/**
 * Every `[perform name …]` that plays the performance `name`, across the
 * given Story files (macro bodies included), for an editor to rename it:
 * replace each use's `length` characters at `offset`, last first.
 */
export function findStoryPerformanceUses(files: Readonly<Record<string, string>>, name: string): StoryPerformanceUse[] {
  const wanted = name.toLowerCase();
  const uses: StoryPerformanceUse[] = [];
  const pattern = /^([ \t\u3000]*\[[ \t]*perform[ \t]+(?:name[ \t]*=[ \t]*)?)(["']?)([^\s\]"'=]+)\2(?=[\s\]])/gmu;
  for (const [path, source] of Object.entries(files)) {
    if (!path.endsWith(".pxstory")) continue;
    for (const match of source.matchAll(pattern)) {
      if (match[3]!.toLowerCase() !== wanted) continue;
      const offset = match.index! + match[1]!.length + match[2]!.length;
      const before = source.slice(0, offset);
      const line = before.split("\n").length;
      uses.push({path, line, column: offset - before.lastIndexOf("\n"), offset, length: match[3]!.length});
    }
  }
  return uses;
}
