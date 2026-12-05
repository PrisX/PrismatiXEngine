// @ts-nocheck -- ported as written from the independent review's differential fuzzer
// (story-flow-oracle.test.ts runs it); kept close to the original so the two can be compared.
// Walker of the compiled Runtime IR, modelled on PrismatiXEngine/Engine/Session/RuntimeIrAdapter.cpp
// (condition/else/endCondition -> branch + labels by a stack over the whole op list) and
// Engine/VN/Runtime/VM.cpp + VMChoices.cpp (consecutive choice ops are one menu; a pick
// skips the block then jumps to the target; timeouts).
import {Budget} from "./source-interpreter.js";

export function prepare(ir) {
  const ops = ir.operations;
  const labels = new Map();
  const bounds = new Map(); // condition index -> {else, end}
  const owner = new Map();
  const stack = [];
  for (let i = 0; i < ops.length; i++) {
    const op = ops[i];
    if (op.kind === "label") { if (!labels.has(op.arguments.target)) labels.set(op.arguments.target, i); }
    if (op.kind === "condition") { stack.push(i); bounds.set(i, {else: -1, end: -1}); }
    else if (op.kind === "else" && stack.length) { bounds.get(stack.at(-1)).else = i; owner.set(i, stack.at(-1)); }
    else if (op.kind === "endCondition" && stack.length) { const c = stack.pop(); bounds.get(c).end = i; owner.set(i, c); }
  }
  return {ops, labels, bounds, owner};
}

export function runIr(prep, init, picker, {maxSteps = 200000} = {}) {
  const {ops, labels, bounds, owner} = prep;
  const globals = new Map(Object.entries(init).map(([k, v]) => [k, clone(v)]));
  const frames = [];
  const trace = [];
  let pc = 0, steps = 0;
  const lookup = (name) => {
    const f = frames.at(-1);
    if (f && f.locals.has(name)) return f.locals.get(name);
    if (globals.has(name)) return globals.get(name);
    throw new Error(`ir: unknown variable ${name} at op ${pc}`);
  };
  const evj = (json) => ev(typeof json === "string" ? JSON.parse(json) : json);
  const ev = (e) => {
    switch (e.kind) {
      case "literal": return e.value;
      case "variable": return lookup(e.name);
      case "unary": {
        const v = ev(e.operand ?? e.value ?? e.argument);
        if (e.op === "not") return !v;
        if (e.op === "negate" || e.op === "minus") return -v;
        throw new Error("unary " + e.op);
      }
      case "binary": {
        if (e.op === "and") return ev(e.left) && ev(e.right);
        if (e.op === "or") return ev(e.left) || ev(e.right);
        const l = ev(e.left), r = ev(e.right);
        switch (e.op) {
          case "add": return typeof l === "string" || typeof r === "string" ? String(l) + String(r) : l + r;
          case "subtract": return l - r;
          case "multiply": return l * r;
          case "equal": return l === r;
          case "not-equal": case "notEqual": return l !== r;
          case "less": return l < r;
          case "less-equal": case "lessEqual": return l <= r;
          case "greater": return l > r;
          case "greater-equal": case "greaterEqual": return l >= r;
        }
        throw new Error("binary " + e.op);
      }
      case "call": {
        const a = e.arguments.map(ev);
        switch (e.name) {
          case "max": return Math.max(...a);
          case "min": return Math.min(...a);
          case "abs": return Math.abs(a[0]);
          case "count": return a[0] instanceof Map ? a[0].size : a[0].length;
          case "has": return a[0] instanceof Map ? a[0].has(a[1]) : a[0].some((x) => x === a[1]);
          case "get": return a[0].has(a[1]) ? a[0].get(a[1]) : (a[2] ?? 0);
          case "item": return a[0][a[1] - 1];
          case "listAdd": return a[0].length >= 10000 ? a[0] : [...a[0], a[1]];
          case "listRemove": { const k = a[0].indexOf(a[1]); return k < 0 ? a[0] : [...a[0].slice(0, k), ...a[0].slice(k + 1)]; }
          case "listClear": return [];
          case "tableAdd": { const m = new Map(a[0]); m.set(a[1], (m.get(a[1]) ?? 0) + (a[2] ?? 1)); return m; }
          case "tablePut": { const m = new Map(a[0]); m.set(a[1], a[2]); return m; }
          case "tableRemove": { const m = new Map(a[0]); m.delete(a[1]); return m; }
          case "tableClear": return new Map();
        }
        throw new Error("call " + e.name);
      }
    }
    throw new Error("expr kind " + e.kind + " " + JSON.stringify(e));
  };
  const literal = (value, type) => {
    if (type === "integer" || type === "number") return Number(value);
    if (type === "boolean") return value === "true";
    if (type === "list") return JSON.parse(value);
    return value;
  };
  const assign = (args, value) => {
    const f = frames.at(-1);
    if (args.scope === "local") { if (!f) throw new Error("local outside call"); f.locals.set(args.name, value); return; }
    globals.set(args.name, value);
  };
  const shownText = (args) => {
    let text = args.text ?? "";
    if (args.interpolations) {
    }
    const list = args.interpolations ? JSON.parse(args.interpolations) : [];
    if (args.conditions) throw new Error("inline conditions not modelled");
    // as VariableStore::Substitute: {{, {=N}, {name}; anything else as written
    let out = "";
    for (let i = 0; i < text.length;) {
      if (text[i] === "{" && text[i + 1] === "{") { out += "{"; i += 2; continue; }
      if (text[i] === "{") {
        const close = text.indexOf("}", i);
        if (close >= 0) {
          const key = text.slice(i + 1, close);
          const m = /^=(\d+)$/.exec(key);
          if (m && list[Number(m[1])] !== undefined) { out += String(ev(list[Number(m[1])])); i = close + 1; continue; }
          if (/^[A-Za-z0-9_\u0080-\u{10FFFF}]+$/u.test(key)) {
            const f = frames.at(-1);
            if ((f && f.locals.has(key)) || globals.has(key)) { out += String(lookup(key)); i = close + 1; continue; }
          }
        }
      }
      out += text[i++];
    }
    return out;
  };
  const jumpTo = (target) => {
    if (!target) return false;
    const at = labels.get(target);
    if (at === undefined) throw new Error("ir: unknown label " + target);
    pc = at;
    return true;
  };
  const skipBlock = () => { while (pc < ops.length && ops[pc].kind === "choiceOption") pc++; };

  for (;;) {
    if (++steps > maxSteps) throw new Budget("ir budget");
    if (pc >= ops.length) break;
    const op = ops[pc];
    const a = op.arguments;
    switch (op.kind) {
      case "label": pc++; break;
      case "jump": jumpTo(a.target) || pc++; break;
      case "endStory": return {trace, globals};
      case "condition": {
        const b = bounds.get(pc);
        if (ev(JSON.parse(a.expression))) pc++;
        else pc = b.else >= 0 ? b.else + 1 : b.end + 1;
        break;
      }
      case "else": { const c = owner.get(pc); pc = bounds.get(c).end + 1; break; }
      case "endCondition": pc++; break;
      case "narration": trace.push(["line", "", shownText(a)]); pc++; break;
      case "dialogue": trace.push(["line", a.speaker, shownText(a)]); pc++; break;
      case "wait": trace.push(["wait"]); pc++; break;
      case "setVariable": {
        let value;
        if (a.expression !== undefined) value = evj(a.expression);
        else if (a.add !== undefined) value = lookup(a.name) + Number(a.add);
        else value = literal(a.value, a.type);
        assign(a, value);
        pc++;
        break;
      }
      case "callFragment": {
        const args = a.args ? JSON.parse(a.args) : {};
        const locals = new Map();
        for (const [k, v] of Object.entries(args)) locals.set(k, ev(v));
        if (frames.length >= 256) throw new Error("ir depth");
        frames.push({locals, ret: pc + 1, result: a.result, resultScope: a.resultScope});
        jumpTo(a.target);
        // the label applies the defaults of the parameters left out
        const label = ops[pc];
        if (label.arguments.params) for (const p of JSON.parse(label.arguments.params))
          if (!locals.has(p.name)) locals.set(p.name, literal(p.value, p.type));
        break;
      }
      case "return": {
        if (!frames.length) { pc++; break; }
        const value = a.expression ? evj(a.expression) : undefined;
        const f = frames.pop();
        if (f.result && value !== undefined) {
          if (f.resultScope === "local") frames.at(-1).locals.set(f.result, value);
          else globals.set(f.result, value);
        }
        pc = f.ret;
        break;
      }
      case "choiceOption": {
        const first = a;
        const shown = [];
        let i = pc, written = 0, timeoutChoice = -1;
        while (i < ops.length && ops[i].kind === "choiceOption") {
          const o = ops[i].arguments;
          written++;
          const offered = !o.condition || ev(JSON.parse(o.condition));
          const greyed = !offered && o.else === "disabled";
          if (offered || greyed) {
            if (first.timeout && Number(first.timeoutOption ?? 0) === written && !greyed) timeoutChoice = shown.length;
            shown.push({text: shownText(o), target: o.target, disabled: greyed});
          }
          i++;
        }
        const timed = first.timeout !== undefined;
        const selectable = shown.some((x) => !x.disabled);
        if (!selectable && !timed) { skipBlock(); break; }
        const view = shown.map((x) => [x.text, x.disabled]);
        const pick = picker(view, timed);
        trace.push(["choice", view, pick]);
        if (pick === "timeout") {
          if (first.timeoutOption && timeoutChoice >= 0 && !shown[timeoutChoice].disabled) {
            skipBlock(); jumpTo(shown[timeoutChoice].target);
          } else { skipBlock(); if (!first.timeoutOption) jumpTo(first.timeoutTarget); }
          break;
        }
        skipBlock();
        jumpTo(shown[pick].target);
        break;
      }
      default:
        throw new Error("ir: unmodelled op " + op.kind);
    }
  }
  return {trace, globals};
}

function clone(v) { return v instanceof Map ? new Map(v) : Array.isArray(v) ? [...v] : v; }
