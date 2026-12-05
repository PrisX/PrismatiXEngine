// @ts-nocheck -- ported as written from the independent review's differential fuzzer
// (story-flow-oracle.test.ts runs it); kept close to the original so the two can be compared.
// Random VALID Story generator. Produces an AST (interpreted by interp-src.mjs
// with the reference semantics) and renders it to .pxstory text, keeping for
// every rendered line a stable key (for identity checks) and its nesting.

export function rng(seed) {
  let s = (seed >>> 0) || 1;
  const next = () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; };
  return {
    next,
    int: (n) => Math.floor(next() * n),
    pick: (a) => a[Math.floor(next() * a.length)],
    chance: (p) => next() < p,
  };
}

// name pools: canonical (NFKC) name and the spellings a writer may use
export const INT_VARS = [
  {name: "好感度", spell: ["好感度"]},
  {name: "カネ", spell: ["ｶﾈ", "カネ"]},
  {name: "HP", spell: ["ＨＰ", "HP"]},
  {name: "ガ数", spell: ["ガ数", "ガ数"]},
  {name: "fi値", spell: ["ﬁ値", "fi値"]},
  {name: "score", spell: ["score"]},
  {name: "ガメ", spell: ["ｶﾞﾒ", "ガメ"]},
];
export const BOOL_VARS = [{name: "flag", spell: ["flag"]}, {name: "星", spell: ["星"]}];
export const LIST = {name: "所持品", spell: ["所持品"]};
export const CONST = {name: "定数", spell: ["定数"], items: [1, 2, 3]};
export const TABLE = {name: "回数", spell: ["回数"]};
export const TABLE_KEYS = ["k", "会話", "j"];
export const LABEL_NAMES = [
  {name: "第1章", spell: ["第１章", "第1章"]},
  {name: "シーン2", spell: ["ｼｰﾝ2", "シーン2"]},
  {name: "end", spell: ["end"]},
  {name: "chapter-1.intro", spell: ["chapter-1.intro"]},
  {name: "if", spell: ["if"]},
  {name: "公園_夜", spell: ["公園_夜"]},
  {name: "rain", spell: ["rain"]},
  {name: "ガ終", spell: ["ガ終", "ガ終"]},
];
export const SUB_NAMES = [
  {name: "値段を出す", spell: ["値段を出す"]},
  {name: "calc", spell: ["calc"]},
  {name: "サブ", spell: ["ｻﾌﾞ", "サブ"]},
];
const PARAM_POOL = [
  {name: "個数", spell: ["個数"]},
  {name: "カウント", spell: ["ｶｳﾝﾄ", "カウント"]},
  {name: "p", spell: ["p"]},
];
const SPEAKERS = ["白音", "guide", "湊", "Aoi"];
const WORDS = ["今日は雨。", "雨還在下。", "很久很久以前", "一起撐吧", "「待って！」", "ふう……", "星が見える",
  "回家了。", "第一顆星亮起了", "おはよう", "Hello there", "いいね", "그래", "Ça va", "x", "淋濕了。", "（小声で）"];
const OPTION_WORDS = ["撐傘", "淋雨", "什麼都不說", "看看星星", "聽個故事", "回家", "告白する", "何もしない",
  "Go", "Stay", "はい", "いいえ", "yes", "手を伸ばす", "見送る"];

// The findings the review worked around are fixed: generate them too.
export let AVOID_KNOWN = false;
export function generate(seed, opts = {}) {
  const R = rng(seed);
  const dup = opts.duplicates ?? R.chance(0.3); // many identical lines
  let forCounter = 0, whileCounter = 0, lineCounter = 0;
  const nlabels = R.int(4);
  const labels = R.chance(0.5) ? LABEL_NAMES.slice() : [];
  // choose labels
  const pickedLabels = [];
  const lpool = LABEL_NAMES.slice();
  for (let i = 0; i < nlabels && lpool.length; i++) pickedLabels.push(lpool.splice(R.int(lpool.length), 1)[0]);
  const nsubs = R.int(3);
  const subs = [];
  const spool = SUB_NAMES.slice();
  for (let i = 0; i < nsubs; i++) {
    const nm = spool.splice(R.int(spool.length), 1)[0];
    const params = [{name: "d", spell: ["d"], def: 0}];
    const pp = PARAM_POOL.slice();
    for (let k = R.int(3); k > 0; k--) params.push({...pp.splice(R.int(pp.length), 1)[0], def: R.int(4)});
    subs.push({index: i, label: nm, params, locals: [{name: "単価", spell: ["単価"], def: R.int(5)}, {name: "t", spell: ["t"], def: 0}],
      whileLocals: [], body: null});
  }
  const intVars = INT_VARS.slice(0, 3 + R.int(INT_VARS.length - 2));
  const whileVars = []; // global loop counters
  const key = () => `L${lineCounter++}`;

  const spell = (n) => R.pick(n.spell);

  // ---- expressions
  function scopeInts(ctx) {
    const out = intVars.map((v) => ({name: v.name, spell: v.spell}));
    if (ctx.sub) for (const p of [...ctx.sub.params, ...ctx.sub.locals]) out.push(p);
    for (const f of ctx.forVars) out.push(f);
    return out;
  }
  function genInt(ctx, depth = 0) {
    const r = R.next();
    if (depth > 2 || r < 0.3) return {k: "int", v: R.int(10)};
    if (r < 0.6) { const v = R.pick(scopeInts(ctx)); return {k: "var", name: v.name, spell: spell(v)}; }
    if (r < 0.8) return {k: "bin", op: R.pick(["+", "-", "+", "*"]), l: genInt(ctx, depth + 1),
      r: R.chance(0.5) ? {k: "int", v: R.int(4)} : genInt(ctx, depth + 2)};
    if (r < 0.85) return {k: "fn", fn: R.pick(["max", "min"]), args: [genInt(ctx, depth + 1), genInt(ctx, depth + 1)]};
    if (r < 0.88) return {k: "fn", fn: "abs", args: [genInt(ctx, depth + 1)]};
    if (r < 0.92) return {k: "fn", fn: "count", args: [{k: "var", name: LIST.name, spell: spell(LIST)}]};
    if (r < 0.96) return {k: "fn", fn: "get", args: [{k: "var", name: TABLE.name, spell: spell(TABLE)}, {k: "str", v: R.pick(TABLE_KEYS)}]};
    return {k: "fn", fn: "item", args: [{k: "var", name: CONST.name, spell: spell(CONST)}, {k: "int", v: 1 + R.int(3)}]};
  }
  function genBool(ctx, depth = 0) {
    const r = R.next();
    if (depth > 2 || r < 0.45) return {k: "bin", op: R.pick(["==", "!=", "<", "<=", ">", ">="]), l: genInt(ctx, depth + 1), r: genInt(ctx, depth + 1)};
    if (r < 0.6) { const v = R.pick(BOOL_VARS); return {k: "var", name: v.name, spell: spell(v)}; }
    if (r < 0.75) return {k: "bin", op: R.pick(["&&", "||"]), l: genBool(ctx, depth + 1), r: genBool(ctx, depth + 1)};
    if (r < 0.85) return {k: "not", e: genBool(ctx, depth + 1)};
    if (r < 0.93) return {k: "fn", fn: "has", args: [{k: "var", name: LIST.name, spell: spell(LIST)}, {k: "int", v: R.int(5)}]};
    return {k: "fn", fn: "has", args: [{k: "var", name: TABLE.name, spell: spell(TABLE)}, {k: "str", v: R.pick(TABLE_KEYS)}]};
  }

  // ---- text
  function genText(ctx, inChoice) {
    const parts = [];
    const n = 1 + R.int(3);
    for (let i = 0; i < n; i++) {
      if (R.chance(0.25)) parts.push({expr: genInt(ctx)});
      else if (R.chance(0.05)) parts.push({lit: "{笑}", escape: "{{笑}"});
      else if (R.chance(0.04)) parts.push({lit: "（{笑}）"});
      else parts.push({lit: R.pick(WORDS)});
    }
    // leading forms that must stay text
    const lead = R.next();
    if (lead < 0.06) parts.unshift({lit: "- ", escape: "-- "});     // shows "- "
    else if (lead < 0.1) parts.unshift({lit: "->", escape: "-->"});  // shows "->"
    else if (lead < 0.12) parts.unshift({lit: "-- ", escape: "--- "});
    else if (lead < 0.15) parts.unshift({lit: "-3度の朝"});
    else if (lead < 0.17) parts.unshift({lit: "―"});
    else if (lead < 0.19) parts.unshift({lit: "ー"});
    if (parts[0].lit !== undefined && parts[0].lit.startsWith(" ")) parts[0].lit = parts[0].lit.trimStart();
    // avoid leading characters with meaning
    return parts;
  }

  // ---- statements
  function genBlock(ctx, n, depth) {
    const out = [];
    for (let i = 0; i < n; i++) out.push(genStmt(ctx, depth));
    // a long-form choice next to another choice would be one menu: keep a line between
    for (let i = out.length - 1; i >= 0; i--) {
      if (out[i].t !== "longchoice" && out[i].t !== "choice") continue;
      let j = i + 1;
      while (j < out.length && (out[j].t === "blank" || out[j].t === "comment" || out[j].t === "var")) j++;
      if (j < out.length && (out[j].t === "longchoice" || (out[i].t === "longchoice" && out[j].t === "choice")))
        out.splice(i + 1, 0, {t: "text", parts: [{lit: "間"}], key: key()});
      // known finding: a [var] between two blocks merges them into one menu (story.ts:2342)
      if (AVOID_KNOWN && out[i].t === "choice" && j < out.length && out[j].t === "choice" && out.slice(i + 1, j).some((x) => x.t === "var"))
        out.splice(i + 1, 0, {t: "text", parts: [{lit: "間"}], key: key()});
    }
    return out;
  }
  function genStmt(ctx, depth) {
    const r = R.next();
    const deep = depth >= 3;
    if (dup && r < 0.12) return {t: "add", var: intVars[0].name, spell: intVars[0].spell[0], n: 1, key: key()};
    if (r < 0.2) return {t: "text", parts: genText(ctx), cont: R.chance(0.1) ? genText(ctx) : null, key: key()};
    if (r < 0.25) return {t: "say", speaker: R.pick(SPEAKERS), parts: genText(ctx), key: key()};
    if (r < 0.28) { const sp = R.pick(SPEAKERS); return {t: "speakerBlock", speaker: sp,
      lines: Array.from({length: 1 + R.int(2)}, () => ({parts: genText(ctx), key: key()})), key: key(), blankKey: key()}; }
    if (r < 0.36) { const v = R.pick(scopeIntsSettable(ctx)); return {t: "set", var: v.name, spell: spell(v), expr: genInt(ctx), key: key()}; }
    if (r < 0.40) { const v = R.pick(BOOL_VARS); return {t: "set", var: v.name, spell: spell(v), expr: genBool(ctx), key: key(), bool: true}; }
    if (r < 0.44) { const v = R.pick(intVars); return {t: "add", var: v.name, spell: spell(v), n: R.int(5) - 2, key: key()}; }
    if (r < 0.48) {
      if (ctx.iterating.has(LIST.name)) return {t: "comment", text: "; nothing", key: key()};
      const k = R.int(4);
      if (k === 0 || k === 3) return {t: "listadd", expr: noComma(genInt(ctx)), key: key()};
      if (k === 1) return {t: "listremove", expr: {k: "int", v: R.int(5)}, key: key()};
      return {t: "listclear", key: key()};
    }
    if (r < 0.51) {
      const k = R.int(4);
      if (k === 0) return {t: "tableadd", tkey: R.pick(TABLE_KEYS), n: R.chance(0.5) ? null : R.int(4), key: key()};
      if (k === 1) return {t: "tableset", tkey: R.pick(TABLE_KEYS), expr: noComma(genInt(ctx)), key: key()};
      if (k === 2) return {t: "tableremove", tkey: R.pick(TABLE_KEYS), key: key()};
      return {t: "tableclear", key: key()};
    }
    if (r < 0.53) return {t: "comment", text: R.pick(["; メモ", "; TODO 直す", ";", "; - not an option"]), key: key()};
    if (r < 0.55) return {t: "blank", key: key()};
    if (r < 0.56) return {t: "var", key: key()}; // an agreeing re-declaration: no operation
    if (r < 0.57) return R.chance(0.5) ? {t: "wait", key: key()} : {t: "macro", speaker: R.pick(SPEAKERS), text: R.pick(["「待って！」", "ふう……", "おはよう"]), key: key()};
    if (!deep && r < 0.66) {
      const branches = [{cond: genBool(ctx), body: genBlock(ctx, 1 + R.int(3), depth + 1), key: key()}];
      while (R.chance(0.3)) branches.push({cond: genBool(ctx), body: genBlock(ctx, R.int(3), depth + 1), key: key()});
      const els = R.chance(0.5) ? {body: genBlock(ctx, R.int(3), depth + 1), key: key()} : null;
      return {t: "if", branches, else: els, endKey: key()};
    }
    if (!deep && r < 0.72) return genWhile(ctx, depth);
    if (!deep && r < 0.76) return genFor(ctx, depth);
    if (ctx.loops > 0 && r < 0.79) return {t: R.chance(0.5) ? "break" : "continue", key: key()};
    if (!deep && r < 0.90) return genChoice(ctx, depth);
    if (r < 0.93 && ctx.canJump && labelsAfter(ctx).length) {
      const l = R.pick(labelsAfter(ctx));
      return {t: "jump", label: l.name, spell: spell(l), key: key()};
    }
    if (r < 0.95 && calleesFrom(ctx).length) return genCall(ctx);
    if (r < 0.96 && ctx.sub && depth > 0) return {t: "return", expr: genInt(ctx), key: key()};
    if (r < 0.965 && !ctx.sub) return {t: "end", key: key()};
    if (r < 0.98 && !deep && !ctx.sub) return genLongChoice(ctx);
    return {t: "text", parts: genText(ctx), key: key()};
  }
  function noComma(e) { return renderExpr(e).includes(",") ? {k: "int", v: R.int(9)} : e; }
  function scopeIntsSettable(ctx) {
    // for-variables cannot be set inside their loop
    const out = intVars.map((v) => ({name: v.name, spell: v.spell}));
    if (ctx.sub) for (const p of [...ctx.sub.params.filter((p) => p.name !== "d"), ...ctx.sub.locals]) out.push(p);
    return out;
  }
  function labelsAfter(ctx) { return pickedLabels.filter((_, i) => i > ctx.labelIndex); }
  function calleesFrom(ctx) {
    if (!ctx.sub) return subs;
    return subs.filter((s) => s.index >= ctx.sub.index);
  }
  function genCall(ctx) {
    const sub = R.pick(calleesFrom(ctx));
    const self = ctx.sub && sub.index === ctx.sub.index;
    const args = [];
    for (const p of sub.params) {
      if (p.name === "d") {
        args.push({p, expr: self ? {k: "bin", op: "-", l: {k: "var", name: "d", spell: "d"}, r: {k: "int", v: 1}} : {k: "int", v: R.int(3)}});
      } else if (R.chance(0.6)) args.push({p, expr: genInt(ctx)});
    }
    // shuffle argument order
    for (let i = args.length - 1; i > 0; i--) { const j = R.int(i + 1); [args[i], args[j]] = [args[j], args[i]]; }
    const resultVar = R.chance(0.6) ? R.pick(scopeIntsSettable(ctx)) : null;
    const call = {t: "call", sub: sub.label.name, subSpell: spell(sub.label), args, result: resultVar?.name, resultSpell: resultVar ? spell(resultVar) : null, key: key()};
    if (self) return {t: "if", branches: [{cond: {k: "bin", op: ">", l: {k: "var", name: "d", spell: "d"}, r: {k: "int", v: 0}}, body: [call], key: key()}], else: null, endKey: key()};
    return call;
  }
  function genWhile(ctx, depth) {
    let counter;
    if (ctx.sub) {
      counter = {name: `w${whileCounter++}`, def: 0}; counter.spell = [counter.name];
      ctx.sub.whileLocals.push(counter);
    } else {
      counter = {name: `ループ${whileCounter++}`, def: 0}; counter.spell = [counter.name];
      whileVars.push(counter);
    }
    const limit = 1 + R.int(3);
    const extra = R.chance(0.3) ? genBool(ctx) : null;
    const inner = {...ctx, loops: ctx.loops + 1};
    const body = genBlock(inner, 1 + R.int(3), depth + 1);
    return {t: "while", counter: counter.name, limit, extra, body, resetKey: key(), key: key(), incKey: key(), endKey: key()};
  }
  function genFor(ctx, depth) {
    const list = ctx.iterating.has(LIST.name) || R.chance(0.4) ? CONST : LIST;
    const v = {name: R.chance(0.5) ? `項目${forCounter++}` : `x${forCounter++}`};
    v.spell = [v.name];
    const inner = {...ctx, loops: ctx.loops + 1, forVars: [...ctx.forVars, v], iterating: new Set([...ctx.iterating, list.name])};
    const body = genBlock(inner, 1 + R.int(3), depth + 1);
    return {t: "for", var: v.name, list: list.name, listSpell: spell(list), body, key: key(), endKey: key()};
  }
  function genOption(ctx, depth, i) {
    const o = {text: R.pick(OPTION_WORDS) + (dup ? "" : String(i)), key: key()};
    if (R.chance(0.1)) o.quoted = true, o.text = o.text + " -> " + R.pick(OPTION_WORDS);
    if (R.chance(0.08) && !o.quoted) o.textExpr = genInt(ctx);
    if (ctx.canJump && labelsAfter(ctx).length && R.chance(0.3)) { const l = R.pick(labelsAfter(ctx)); o.target = l.name; o.targetSpell = spell(l); }
    if (R.chance(0.25) && o.target !== "if") {
      o.cond = genBool(ctx);
      if (R.chance(0.5)) { o.disabled = true; if (R.chance(0.5)) o.reason = R.pick(["もう少し仲良くなってから", "not yet"]); }
    }
    if (o.quoted && !o.target && !o.cond) delete o.quoted, o.text = o.text.replace(/ -> .*/, "");
    if (R.chance(0.7)) o.body = dup && R.chance(0.5) ? [{t: "add", var: intVars[0].name, spell: intVars[0].spell[0], n: 1, key: key()}]
      : genBlock(ctx, R.int(4), depth + 1);
    if (o.body && o.body.length === 0) delete o.body;
    if (!AVOID_KNOWN && o.body && R.chance(0.12)) o.body.push({t: "text", parts: genText(ctx), dangling: true, key: key()});
    o.sep = R.pick([" ", " ", " ", "	", "　"]);
    if (R.chance(0.1)) o.before = R.pick(["blank", "comment"]), o.beforeKey = key();
    return o;
  }
  function genChoice(ctx, depth) {
    const n = 1 + R.int(4);
    const options = Array.from({length: n}, (_, i) => genOption(ctx, depth, i));
    const c = {t: "choice", options, key: key(), endKey: key()};
    if (R.chance(0.2)) {
      c.duration = R.pick(["2s", "500ms", "5s"]);
      if (ctx.canJump && labelsAfter(ctx).length && R.chance(0.3)) { const l = R.pick(labelsAfter(ctx)); c.defaultLabel = l.name; c.defaultSpell = spell(l); }
      else c.defaultOption = 1 + R.int(n);
    }
    // adjacent second block, sometimes with something between that emits nothing
    if (R.chance(0.15)) {
      const between = R.pick([null, "blank", "comment", "var"]);
      const m = 1 + R.int(2);
      c.next = {t: "choice", options: Array.from({length: m}, (_, i) => genOption(ctx, depth, i + 10)), key: key(), endKey: key(), between, betweenKey: key()};
    }
    return c;
  }
  function genLongChoice(ctx) {
    // [choice text=... goto=...] lines: a group without bodies
    const n = 1 + R.int(3);
    const options = Array.from({length: n}, (_, i) => {
      const o = {text: R.pick(OPTION_WORDS) + i, key: key()};
      if (ctx.canJump && labelsAfter(ctx).length && R.chance(0.5)) { const l = R.pick(labelsAfter(ctx)); o.target = l.name; o.targetSpell = spell(l); }
      if (R.chance(0.3)) { o.cond = genBool(ctx); if (renderExpr(o.cond).includes('"')) delete o.cond; }
      return o;
    });
    return {t: "longchoice", options};
  }

  // ---- the story
  const mainCtx = {sub: null, loops: 0, forVars: [], iterating: new Set(), canJump: true, labelIndex: -1};
  const main = genBlock(mainCtx, 3 + R.int(8), 0);
  const labelBlocks = pickedLabels.map((l, i) => {
    const ctx = {...mainCtx, labelIndex: i};
    const body = genBlock(ctx, 1 + R.int(4), 0);
    const after = pickedLabels.slice(i + 1);
    const tail = after.length && R.chance(0.4) ? {t: "jump", label: (() => { const x = R.pick(after); return x; })(), key: key()} : {t: "end", key: key()};
    if (tail.t === "jump") { tail.spell = spell(tail.label); tail.label = tail.label.name; }
    return {label: l, spell: spell(l), body, tail, key: key()};
  });
  for (const sub of subs) {
    const ctx = {sub, loops: 0, forVars: [], iterating: new Set([LIST.name]), canJump: false, labelIndex: 99};
    sub.body = genBlock(ctx, 1 + R.int(5), 0);
    sub.ret = genInt(ctx);
    sub.key = key(); sub.retKey = key(); sub.localKeys = sub.locals.map(() => key());
    sub.spell = spell(sub.label);
  }
  return {seed, intVars, whileVars, main, mainEndKey: key(), labelBlocks, subs, declKeys: [], dup};
}

// ---------------------------------------------------------------- rendering
const PREC = {"||": 1, "&&": 2, "==": 3, "!=": 3, "<": 4, "<=": 4, ">": 4, ">=": 4, "+": 5, "-": 5, "*": 6};
export function renderExpr(e, parent = 0, right = false) {
  switch (e.k) {
    case "int": return String(e.v);
    case "str": return JSON.stringify(e.v);
    case "var": return e.spell ?? e.name;
    case "not": return `!${wrap(e.e)}`;
    case "fn": return `${e.fn}(${e.args.map((a) => renderExpr(a)).join(", ")})`;
    case "bin": {
      const p = PREC[e.op];
      const s = `${renderExpr(e.l, p)} ${e.op} ${renderExpr(e.r, p, true)}`;
      return p < parent || (right && p === parent) ? `(${s})` : s;
    }
  }
  throw new Error("expr " + e.k);
}
// [list.add]/[table.set] read each operand as one word (finding: words after it are dropped)
function compact(e) { return renderExpr(e).replace(/ /g, ""); }
function wrap(e) { return e.k === "int" || e.k === "var" || e.k === "fn" ? renderExpr(e) : `(${renderExpr(e)})`; }

function renderParts(parts) {
  return parts.map((p) => p.expr ? `{${renderExpr(p.expr)}}` : p.escape ?? p.lit).join("");
}

// lines: {text, key, depth, kind}
export function render(story) {
  const lines = [];
  const push = (text, key, depth, kind = "line") => lines.push({text, key, depth, kind});
  // declarations
  for (const v of story.intVars) push(`[var ${v.spell[0]}=0]`, "decl:" + v.name, 0, "decl");
  for (const v of story.whileVars) push(`[var ${v.name}=0]`, "decl:" + v.name, 0, "decl");
  push(`[var flag=false]`, "decl:flag", 0, "decl");
  push(`[var 星=true]`, "decl:星", 0, "decl");
  push(`[var 所持品=[]]`, "decl:L", 0, "decl");
  push(`[var 定数=[1, 2, 3]]`, "decl:C", 0, "decl");
  push(`[var 回数={}]`, "decl:T", 0, "decl");
  push(`[macro 叫ぶ 誰 台詞]`, "macro:h", 0, "decl");
  push(`@%誰 %台詞`, "macro:1", 1, "decl");
  push(`[add 好感度 1]`, "macro:2", 1, "decl");
  push(`[endmacro]`, "macro:e", 0, "decl");
  const block = (stmts, depth, ctx) => { for (const s of stmts) stmt(s, depth, ctx); };
  const stmt = (s, depth, ctx) => {
    switch (s.t) {
      case "text": {
        if (s.dangling) { push(renderParts(s.parts) + "\\", s.key, depth); break; }
        if (s.cont) { push(renderParts(s.parts) + "\\", s.key, depth, "cont"); push(renderParts(s.cont), s.key + "+", depth, "contTail"); }
        else push(renderParts(s.parts), s.key, depth);
        break;
      }
      case "say": push(`@${s.speaker} ${s.parts.map((p) => p.expr ? `{${renderExpr(p.expr)}}` : p.lit).join("")}`, s.key, depth); break;
      case "speakerBlock":
        push(`@${s.speaker}`, s.key, depth, "speaker");
        for (const l of s.lines) push(renderParts(l.parts), l.key, depth);
        push("", s.blankKey, depth, "blank");
        break;
      case "set": push(`[set ${s.spell} = ${renderExpr(s.expr)}]`, s.key, depth); break;
      case "add": push(`[add ${s.spell} ${s.n}]`, s.key, depth); break;
      // One calculation after the list, spaces and all ([list.add 所持品 a + 3]).
      case "listadd": push(`[list.add 所持品 ${renderExpr(s.expr)}]`, s.key, depth); break;
      case "listremove": push(`[list.remove 所持品 ${compact(s.expr)}]`, s.key, depth); break;
      case "listclear": push(`[list.clear 所持品]`, s.key, depth); break;
      case "tableadd": push(`[table.add 回数 "${s.tkey}"${s.n === null ? "" : " " + s.n}]`, s.key, depth); break;
      case "tableset": push(`[table.set 回数 "${s.tkey}" ${compact(s.expr)}]`, s.key, depth); break;
      case "tableremove": push(`[table.remove 回数 "${s.tkey}"]`, s.key, depth); break;
      case "tableclear": push(`[table.clear 回数]`, s.key, depth); break;
      case "comment": push(s.text, s.key, depth, "comment"); break;
      case "blank": push("", s.key, depth, "blank"); break;
      case "var": push(`[var 星=true]`, s.key, depth, "decl"); break;
      case "wait": push(`[wait]`, s.key, depth); break;
      case "macro": push(`[叫ぶ ${s.speaker} ${s.text}]`, s.key, depth); break;
      case "if":
        s.branches.forEach((b, i) => { push(i === 0 ? `[if ${renderExpr(b.cond)}]` : `[elseif ${renderExpr(b.cond)}]`, b.key, depth); block(b.body, depth + 1, ctx); });
        if (s.else) { push(`[else]`, s.else.key, depth); block(s.else.body, depth + 1, ctx); }
        push(`[endif]`, s.endKey, depth);
        break;
      case "while":
        push(`[set ${s.counter} = 0]`, s.resetKey, depth);
        push(`[while ${s.counter} < ${s.limit}${s.extra ? " && " + wrap(s.extra) : ""}]`, s.key, depth);
        push(`[add ${s.counter} 1]`, s.incKey, depth + 1);
        block(s.body, depth + 1, ctx);
        push(`[endwhile]`, s.endKey, depth);
        break;
      case "for":
        push(`[for ${s.var} in ${s.listSpell}]`, s.key, depth);
        block(s.body, depth + 1, ctx);
        push(`[endfor]`, s.endKey, depth);
        break;
      case "break": push(`[break]`, s.key, depth); break;
      case "continue": push(`[continue]`, s.key, depth); break;
      case "jump": push(`[jump ${s.spell}]`, s.key, depth); break;
      case "end": push(`[end]`, s.key, depth); break;
      case "return": push(s.expr ? `[return ${renderExpr(s.expr)}]` : `[return]`, s.key, depth); break;
      case "call": {
        const args = s.args.map((a) => `${R0(a.p.spell)}=${renderExpr(a.expr)}`).join(" ");
        push(`[call ${s.subSpell}${args ? " " + args : ""}${s.result ? " -> " + s.resultSpell : ""}]`, s.key, depth);
        break;
      }
      case "choice": {
        renderChoice(s, depth, ctx);
        if (s.next) {
          if (s.next.between === "blank") push("", s.next.betweenKey, depth, "blank");
          if (s.next.between === "comment") push("; 次の選択", s.next.betweenKey, depth, "comment");
          // A line that compiles to nothing: the two blocks stay two menus.
          if (s.next.between === "var") push("[var 星=true]", s.next.betweenKey, depth, "decl");
          renderChoice(s.next, depth, ctx);
        }
        break;
      }
      case "longchoice":
        for (const o of s.options) {
          let line = `[choice text="${o.text}"`;
          if (o.target) line += ` goto=${o.targetSpell}`;
          if (o.cond) line += ` if="${renderExpr(o.cond).replace(/"/g, "\\\"")}"`;
          push(line + "]", o.key, depth);
        }
        break;
      default: throw new Error("render " + s.t);
    }
  };
  const R0 = (spellArr) => spellArr[0];
  const renderChoice = (c, depth, ctx) => {
    let head = "[choice";
    if (c.duration) head += ` duration=${c.duration} default=${c.defaultLabel ? c.defaultSpell : c.defaultOption}`;
    push(head + "]", c.key, depth, "choiceHead");
    for (const o of c.options) {
      let text = o.quoted ? JSON.stringify(o.text) : o.text + (o.textExpr ? `{${renderExpr(o.textExpr)}}` : "");
      if (o.before === "blank") push("", o.beforeKey, depth, "blank");
      if (o.before === "comment") push("; 次の選択肢", o.beforeKey, depth, "comment");
      let line = `-${o.sep ?? " "}${text}`;
      if (o.target || o.cond) {
        line += " ->";
        if (o.target) line += " " + o.targetSpell;
        if (o.cond) {
          line += ` if ${renderExpr(o.cond)}`;
          if (o.disabled) line += " else disabled" + (o.reason ? ` "${o.reason}"` : "");
        }
      }
      push(line, o.key, depth, "option");
      if (o.body) block(o.body, depth + 1, ctx);
    }
    push("[endchoice]", c.endKey, depth, "endchoice");
  };
  block(story.main, 0, {});
  push("[end]", story.mainEndKey, 0);
  for (const lb of story.labelBlocks) {
    push(`*${lb.spell}`, lb.key, 0, "label");
    block(lb.body, 0, {});
    stmt(lb.tail, 0, {});
  }
  for (const sub of story.subs) {
    push(`*${sub.spell} ${sub.params.map((p) => `${p.spell[0]}=${p.def}`).join(" ")}`, sub.key, 0, "label");
    sub.locals.forEach((l, i) => push(`[local ${l.spell[0]}=${l.def}]`, sub.localKeys[i], 0));
    for (const w of sub.whileLocals) push(`[local ${w.name}=0]`, "wl:" + w.name + sub.key, 0);
    block(sub.body, 0, {});
    push(`[return ${renderExpr(sub.ret)}]`, sub.retKey, 0);
  }
  return lines;
}

export function joinLines(lines, {indent = "canonical", eol = "\n", R = null} = {}) {
  return lines.map((l) => {
    if (l.text === "") return "";
    let ind = "";
    if (indent === "canonical") ind = "  ".repeat(l.depth);
    else if (indent === "none") ind = "";
    else if (indent === "random") {
      const n = R.int(4);
      for (let i = 0; i < n; i++) ind += R.pick([" ", "\t", "　", "  "]);
    }
    return ind + l.text;
  }).join(eol) + eol;
}
