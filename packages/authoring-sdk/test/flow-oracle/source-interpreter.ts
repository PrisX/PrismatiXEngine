// @ts-nocheck -- ported as written from the independent review's differential fuzzer
// (story-flow-oracle.test.ts runs it); kept close to the original so the two can be compared.
// Interpreter of the generated AST with the semantics docs/story-reference.md
// gives the SOURCE (not the compiler's lowering).
//   trace: ["line", speaker, text] | ["choice", [[text, disabled]...], pickedIndex|"timeout"] | ["wait"]

class Jump { constructor(label) { this.label = label; } }
class End {}
class Return { constructor(value) { this.value = value; } }
class Break {}
class Continue {}
export class Budget extends Error {}

export function runSource(story, picker, {maxSteps = 20000} = {}) {
  const globals = new Map();
  for (const v of story.intVars) globals.set(v.name, 0);
  for (const v of story.whileVars) globals.set(v.name, 0);
  globals.set("flag", false);
  globals.set("星", true);
  globals.set("所持品", []);
  globals.set("定数", [1, 2, 3]);
  globals.set("回数", new Map());
  const trace = [];
  let steps = 0;
  const frames = []; // {locals: Map}
  const subs = new Map(story.subs.map((s) => [s.label.name, s]));
  const labels = new Map(story.labelBlocks.map((l) => [l.label.name, l]));

  const lookup = (name) => {
    const f = frames.at(-1);
    if (f && f.locals.has(name)) return f.locals.get(name);
    if (globals.has(name)) return globals.get(name);
    throw new Error(`source: unknown variable ${name}`);
  };
  const assign = (name, value) => {
    const f = frames.at(-1);
    if (f && f.locals.has(name)) { f.locals.set(name, value); return; }
    if (globals.has(name)) { globals.set(name, value); return; }
    throw new Error(`source: assign unknown ${name}`);
  };
  const ev = (e) => {
    switch (e.k) {
      case "int": return e.v;
      case "str": return e.v;
      case "var": return lookup(e.name);
      case "not": return !ev(e.e);
      case "fn": {
        const a = e.args.map(ev);
        switch (e.fn) {
          case "max": return Math.max(...a);
          case "min": return Math.min(...a);
          case "abs": return Math.abs(a[0]);
          case "count": return a[0] instanceof Map ? a[0].size : a[0].length;
          case "has": return a[0] instanceof Map ? a[0].has(a[1]) : a[0].some((x) => x === a[1]);
          case "get": return a[0].has(a[1]) ? a[0].get(a[1]) : (a[2] ?? 0);
          case "item": return a[0][a[1] - 1];
        }
        throw new Error("fn " + e.fn);
      }
      case "bin": {
        if (e.op === "&&") return ev(e.l) && ev(e.r);
        if (e.op === "||") return ev(e.l) || ev(e.r);
        const l = ev(e.l), r = ev(e.r);
        switch (e.op) {
          case "+": return l + r; case "-": return l - r; case "*": return l * r;
          case "==": return l === r; case "!=": return l !== r;
          case "<": return l < r; case "<=": return l <= r; case ">": return l > r; case ">=": return l >= r;
        }
      }
    }
    throw new Error("ev " + e.k);
  };
  const show = (parts) => parts.map((p) => p.expr ? String(ev(p.expr)) : p.lit).join("");
  const step = () => { if (++steps > maxSteps) throw new Budget("source budget"); };

  const runBlock = (stmts) => {
    for (let i = 0; i < stmts.length; i++) {
      const s = stmts[i];
      step();
      switch (s.t) {
        case "text": trace.push(["line", "", s.cont ? show(s.parts) + "\n" + show(s.cont) : show(s.parts)]); break;
        case "say": trace.push(["line", s.speaker, show(s.parts)]); break;
        case "speakerBlock": for (const l of s.lines) trace.push(["line", s.speaker, show(l.parts)]); break;
        case "set": assign(s.var, ev(s.expr)); break;
        case "add": assign(s.var, lookup(s.var) + s.n); break;
        case "listadd": { const L = lookup("所持品"); if (L.length < 10000) L.push(ev(s.expr)); break; }
        case "listremove": { const L = lookup("所持品"); const v = ev(s.expr); const k = L.indexOf(v); if (k >= 0) L.splice(k, 1); break; }
        case "listclear": lookup("所持品").length = 0; break;
        case "tableadd": { const T = lookup("回数"); T.set(s.tkey, (T.get(s.tkey) ?? 0) + (s.n ?? 1)); break; }
        case "tableset": lookup("回数").set(s.tkey, ev(s.expr)); break;
        case "tableremove": lookup("回数").delete(s.tkey); break;
        case "tableclear": lookup("回数").clear(); break;
        case "comment": case "blank": case "var": break;
        case "wait": trace.push(["wait"]); break;
        case "macro": trace.push(["line", s.speaker, s.text]); assign("好感度", lookup("好感度") + 1); break;
        case "if": {
          let done = false;
          for (const b of s.branches) if (ev(b.cond)) { runBlock(b.body); done = true; break; }
          if (!done && s.else) runBlock(s.else.body);
          break;
        }
        case "while": {
          assign(s.counter, 0);
          while (lookup(s.counter) < s.limit && (!s.extra || ev(s.extra))) {
            step();
            assign(s.counter, lookup(s.counter) + 1);
            try { runBlock(s.body); } catch (x) { if (x instanceof Break) break; if (x instanceof Continue) continue; throw x; }
          }
          break;
        }
        case "for": {
          const L = lookup(s.list);
          const f = frames.at(-1);
          const scope = f ? f.locals : globals;
          for (let k = 0; k < L.length; k++) {
            step();
            scope.set(s.var, L[k]);
            try { runBlock(s.body); } catch (x) { if (x instanceof Break) break; if (x instanceof Continue) continue; throw x; }
          }
          break;
        }
        case "break": throw new Break();
        case "continue": throw new Continue();
        case "jump": throw new Jump(s.label);
        case "end": throw new End();
        case "return": throw new Return(s.expr ? ev(s.expr) : undefined);
        case "call": {
          const sub = subs.get(s.sub);
          const locals = new Map();
          const args = new Map(s.args.map((a) => [a.p.name, ev(a.expr)]));
          for (const p of sub.params) locals.set(p.name, args.has(p.name) ? args.get(p.name) : p.def);
          if (frames.length >= 256) throw new Error("depth");
          frames.push({locals});
          let value;
          try {
            for (const l of sub.locals) locals.set(l.name, l.def);
            for (const w of sub.whileLocals) locals.set(w.name, 0);
            runBlock(sub.body);
            value = ev(sub.ret);
          } catch (x) {
            if (!(x instanceof Return)) { frames.pop(); throw x; }
            value = x.value;
          }
          frames.pop();
          if (s.result !== undefined && value !== undefined) assign(s.result, value);
          break;
        }
        case "choice": {
          runChoice(s);
          if (s.next) runChoice(s.next);
          break;
        }
        case "longchoice": {
          const offered = s.options.filter((o) => !o.cond || ev(o.cond));
          if (offered.length === 0) break;
          const pick = picker(offered.map((o) => [o.text, false]), false);
          trace.push(["choice", offered.map((o) => [o.text, false]), pick]);
          const o = offered[pick];
          if (o.target) throw new Jump(o.target);
          break;
        }
        default: throw new Error("run " + s.t);
      }
    }
  };
  const optText = (o) => o.textExpr ? o.text + String(ev(o.textExpr)) : o.text;
  const runChoice = (c) => {
    // options shown: condition true, or greyed out with else disabled
    const shown = [];
    for (const [index, o] of c.options.entries()) {
      const ok = !o.cond || ev(o.cond);
      if (ok) shown.push({o, index, disabled: false});
      else if (o.disabled) shown.push({o, index, disabled: true});
    }
    const timed = c.duration !== undefined;
    const selectable = shown.some((x) => !x.disabled);
    if (!selectable && !timed) return; // passed by
    const view = shown.map((x) => [optText(x.o), x.disabled]);
    const pick = picker(view, timed);
    trace.push(["choice", view, pick]);
    let chosen;
    if (pick === "timeout") {
      if (c.defaultLabel !== undefined) throw new Jump(c.defaultLabel);
      const x = shown.find((y) => y.index === c.defaultOption - 1);
      if (!x || x.disabled) return; // nothing chosen: on after the choice
      chosen = x.o;
    } else chosen = shown[pick].o;
    if (chosen.body) runBlock(chosen.body);
    if (chosen.target) throw new Jump(chosen.target);
  };

  let ended = "end";
  try {
    let block = story.main;
    let tail = null;
    for (;;) {
      try {
        runBlock(block);
        if (tail) runBlock([tail]);
        else throw new End();
      } catch (x) {
        if (x instanceof Jump) {
          const l = labels.get(x.label);
          if (!l) throw new Error("source: no label " + x.label);
          block = l.body; tail = l.tail;
          continue;
        }
        throw x;
      }
    }
  } catch (x) {
    if (x instanceof End) ended = "end";
    else if (x instanceof Break || x instanceof Continue || x instanceof Return) throw new Error("stray control " + x.constructor.name);
    else throw x;
  }
  return {trace, globals: snapshot(globals), steps};
}

export function snapshot(globals) {
  const out = {};
  for (const [k, v] of [...globals.entries()].sort(([a], [b]) => a < b ? -1 : 1)) {
    if (k.startsWith("pxfor.") || /^(x|項目)\d+$/.test(k)) continue;
    out[k] = v instanceof Map ? Object.fromEntries([...v.entries()].sort(([a], [b]) => a < b ? -1 : 1)) : Array.isArray(v) ? [...v] : v;
  }
  return out;
}
