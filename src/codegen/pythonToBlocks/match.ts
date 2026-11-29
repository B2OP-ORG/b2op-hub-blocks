// Structural matching of source AST against generator templates.

import { type Expr, type Stmt, dump, shiftSpans } from "./ast";
import { parseExpression } from "./parser";
import { FIELD_PH, LIT_MAX_OFFSET, NUM_SENTINEL, STMT_PH, type Template, VALUE_PH, VAR_PH } from "./templates";

export interface Bindings {
  values: Map<string, Expr>;
  stmts: Map<string, Stmt[]>;
  fields: Map<string, string>;
  /** Template-local name → source name. */
  locals: Map<string, string>;
  /** Inputs matched without the `str()` / `int()` the generator may wrap them in → that wrapper. */
  bare: Map<string, string>;
  /** Matched template nodes (higher = more specific). */
  score: number;
}

export interface MatchEnv {
  /** Source name → device handle name it stands for. */
  aliases: Map<string, string>;
  /** Imported name → dotted path it stands for (`t` → `time`, `sleep` → `time.sleep`). */
  modAliases: Map<string, string>;
  source: string;
}

function newBindings(): Bindings {
  return { values: new Map(), stmts: new Map(), fields: new Map(), locals: new Map(), bare: new Map(), score: 0 };
}

function clone(b: Bindings): Bindings {
  return { values: new Map(b.values), stmts: new Map(b.stmts), fields: new Map(b.fields), locals: new Map(b.locals), bare: new Map(b.bare), score: b.score };
}

function assign(to: Bindings, from: Bindings): void {
  to.values = from.values;
  to.stmts = from.stmts;
  to.fields = from.fields;
  to.locals = from.locals;
  to.bare = from.bare;
  to.score = from.score;
}

function phName(id: string, prefix: string): string | null {
  return id.startsWith(prefix) && id.endsWith("__") && id.length > prefix.length + 2 ? id.slice(prefix.length, -2) : null;
}

const WRAPPERS = new Set(["str", "int", "float"]);

export function matchExpr(tpl: Template, t: Expr, s: Expr, b: Bindings, env: MatchEnv): boolean {
  switch (t.kind) {
    case "Name": {
      const v = phName(t.id, VALUE_PH);
      if (v) {
        const prev = b.values.get(v);
        if (prev) return dump(prev, env.source) === dump(s, env.source);
        b.values.set(v, s);
        return true;
      }
      const f = phName(t.id, FIELD_PH) ?? phName(t.id, VAR_PH);
      if (f) {
        if (s.kind !== "Name") return false;
        return capture(b, f, s.id);
      }
      if (s.kind !== "Name") return false;
      if (tpl.locals.has(t.id)) {
        const prev = b.locals.get(t.id);
        if (prev !== undefined && prev !== s.id) return false;
        b.locals.set(t.id, s.id);
        b.score++;
        return true;
      }
      if (t.id !== s.id && t.id !== env.aliases.get(s.id) && t.id !== env.modAliases.get(s.id)) return false;
      b.score++;
      return true;
    }
    case "Num": {
      if (t.value >= NUM_SENTINEL && t.value < NUM_SENTINEL + 100) {
        const field = tpl.numSentinels.get(t.value);
        if (!field) return false;
        if (s.kind === "Num") return capture(b, field, String(s.value));
        if (s.kind === "UnaryOp" && s.op === "-" && s.operand.kind === "Num") return capture(b, field, String(-s.operand.value));
        return false;
      }
      for (const [base, input] of tpl.litInputs) {
        const offset = t.value - base;
        if (Math.abs(offset) > LIT_MAX_OFFSET) continue;
        // A number literal input the generator adjusted by `offset`.
        const v = s.kind === "Num" ? s.value : s.kind === "UnaryOp" && s.op === "-" && s.operand.kind === "Num" ? -s.operand.value : null;
        if (v === null || !Number.isInteger(v)) return false;
        const lit: Expr = { kind: "Num", raw: String(v - offset), value: v - offset, start: s.start, end: s.end };
        const prev = b.values.get(input);
        if (prev) return dump(prev, env.source) === dump(lit, env.source);
        b.values.set(input, lit);
        return true;
      }
      if (s.kind !== "Num" || s.value !== t.value) return false;
      b.score++;
      return true;
    }
    case "Str": {
      const f = phName(t.value, FIELD_PH);
      if (f) return s.kind === "Str" && capture(b, f, s.value);
      if (s.kind !== "Str" || s.value !== t.value) return false;
      b.score++;
      return true;
    }
    case "Const":
      if (s.kind !== "Const" || s.value !== t.value) return false;
      b.score++;
      return true;
    case "Call": {
      // `str(x)` / `int(x)` around an input are added only for some values:
      // match with or without them.
      if (t.func.kind === "Name" && WRAPPERS.has(t.func.id) && t.args.length === 1 && !t.keywords.length &&
          t.args[0].kind === "Name" && phName(t.args[0].id, VALUE_PH)) {
        const full = clone(b);
        if (s.kind === "Call" && s.func.kind === "Name" && s.func.id === t.func.id && s.args.length === 1 && !s.keywords.length &&
            matchExpr(tpl, t.args[0], s.args[0], full, env)) {
          full.score += 2;
          assign(b, full);
          return true;
        }
        if (!matchExpr(tpl, t.args[0], s, b, env)) return false;
        b.bare.set(phName(t.args[0].id, VALUE_PH)!, t.func.id);
        return true;
      }
      if (s.kind !== "Call" || s.args.length !== t.args.length || s.keywords.length !== t.keywords.length) return false;
      if (!matchExpr(tpl, t.func, s.func, b, env)) return false;
      for (let i = 0; i < t.args.length; i++) if (!matchExpr(tpl, t.args[i], s.args[i], b, env)) return false;
      for (const k of t.keywords) {
        const sk = s.keywords.find((x) => x.arg === k.arg);
        if (!sk || !matchExpr(tpl, k.value, sk.value, b, env)) return false;
      }
      b.score++;
      return true;
    }
    case "Attribute": {
      // `sleep` imported from `time` stands for `time.sleep`.
      if (s.kind === "Name" && env.modAliases.get(s.id)?.includes(".")) s = dotted(env.modAliases.get(s.id)!, s);
      if (s.kind !== "Attribute") return false;
      const f = phName(t.attr, FIELD_PH);
      if (f) {
        if (!capture(b, f, s.attr)) return false;
      } else if (s.attr !== t.attr) return false;
      // `motor_a.x` may be spelled through an alias as a whole (`m.x`).
      if (!matchExpr(tpl, t.value, s.value, b, env)) return false;
      b.score++;
      return true;
    }
    case "Subscript":
      if (s.kind !== "Subscript") return false;
      if (!matchExpr(tpl, t.value, s.value, b, env) || !matchExpr(tpl, t.index, s.index, b, env)) return false;
      b.score++;
      return true;
    case "Slice":
      if (s.kind !== "Slice") return false;
      if (!optMatch(tpl, t.lower, s.lower, b, env) || !optMatch(tpl, t.upper, s.upper, b, env) || !optMatch(tpl, t.step, s.step, b, env)) return false;
      b.score++;
      return true;
    case "List": case "Tuple":
      if (s.kind !== t.kind || s.elts.length !== t.elts.length) return false;
      for (let i = 0; i < t.elts.length; i++) if (!matchExpr(tpl, t.elts[i], s.elts[i], b, env)) return false;
      b.score++;
      return true;
    case "Dict":
      if (s.kind !== "Dict" || s.keys.length !== t.keys.length) return false;
      for (let i = 0; i < t.keys.length; i++) {
        if (!matchExpr(tpl, t.keys[i], s.keys[i], b, env) || !matchExpr(tpl, t.values[i], s.values[i], b, env)) return false;
      }
      b.score++;
      return true;
    case "BinOp":
      if (s.kind !== "BinOp" || s.op !== t.op) return false;
      if (!matchExpr(tpl, t.left, s.left, b, env) || !matchExpr(tpl, t.right, s.right, b, env)) return false;
      b.score++;
      return true;
    case "BoolOp":
      if (s.kind !== "BoolOp" || s.op !== t.op) return false;
      if (!matchExpr(tpl, t.left, s.left, b, env) || !matchExpr(tpl, t.right, s.right, b, env)) return false;
      b.score++;
      return true;
    case "UnaryOp":
      if (s.kind !== "UnaryOp" || s.op !== t.op) return false;
      if (!matchExpr(tpl, t.operand, s.operand, b, env)) return false;
      b.score++;
      return true;
    case "Compare":
      if (s.kind !== "Compare" || s.ops.join() !== t.ops.join()) return false;
      if (!matchExpr(tpl, t.left, s.left, b, env)) return false;
      for (let i = 0; i < t.rights.length; i++) if (!matchExpr(tpl, t.rights[i], s.rights[i], b, env)) return false;
      b.score++;
      return true;
    case "IfExp":
      if (s.kind !== "IfExp") return false;
      if (!matchExpr(tpl, t.test, s.test, b, env) || !matchExpr(tpl, t.body, s.body, b, env) || !matchExpr(tpl, t.orelse, s.orelse, b, env)) return false;
      b.score++;
      return true;
    case "Opaque": {
      if (s.kind !== "Opaque") return false;
      const tt = tpl.source.slice(t.start, t.end);
      const st = env.source.slice(s.start, s.end);
      if (!tt.includes(VALUE_PH)) {
        if (tt.replace(/\s+/g, "") !== st.replace(/\s+/g, "")) return false;
        b.score++;
        return true;
      }
      // Placeholders inside verbatim code (e.g. a comprehension): match the text.
      const { re, names } = opaquePattern(tt);
      const m = re.exec(st);
      if (!m || !m.indices) return false;
      for (let i = 0; i < names.length; i++) {
        const [from] = m.indices[i + 1]!;
        const e = parseExpression(m[i + 1]);
        if (!e) return false;
        const shifted = shiftSpans(e, s.start + from);
        const prev = b.values.get(names[i]);
        if (prev) { if (dump(prev, env.source) !== dump(shifted, env.source)) return false; }
        else b.values.set(names[i], shifted);
      }
      b.score++;
      return true;
    }
  }
}

const opaqueCache = new Map<string, { re: RegExp; names: string[] }>();

function opaquePattern(text: string): { re: RegExp; names: string[] } {
  let hit = opaqueCache.get(text);
  if (hit) return hit;
  const names: string[] = [];
  const parts = text.split(/(__tplv_\w+?__)/);
  const src = parts
    .map((p, i) => {
      if (i % 2) {
        names.push(p.slice(VALUE_PH.length, -2));
        return "([\\s\\S]+?)";
      }
      return p.replace(/[.*+?^${}()|[\]\\]/g, "\\$&").replace(/\s+/g, "\\s*");
    })
    .join("");
  hit = { re: new RegExp(`^\\s*${src}\\s*$`, "d"), names };
  opaqueCache.set(text, hit);
  return hit;
}

/** `a.b.c` as an expression (spans of `at`, so raw text stays the source's). */
function dotted(path: string, at: Expr): Expr {
  const parts = path.split(".");
  let e: Expr = { kind: "Name", id: parts[0], start: at.start, end: at.end };
  for (const p of parts.slice(1)) e = { kind: "Attribute", value: e, attr: p, start: at.start, end: at.end };
  return e;
}

function optMatch(tpl: Template, t: Expr | null, s: Expr | null, b: Bindings, env: MatchEnv): boolean {
  if (!t || !s) return !t && !s;
  return matchExpr(tpl, t, s, b, env);
}

function capture(b: Bindings, field: string, value: string): boolean {
  const prev = b.fields.get(field);
  if (prev !== undefined) return prev === value;
  b.fields.set(field, value);
  return true;
}

function stmtPlaceholder(s: Stmt): string | null {
  return s.kind === "Expr" && s.value.kind === "Name" ? phName(s.value.id, STMT_PH) : null;
}

export function matchStmts(tpl: Template, ts: Stmt[], ss: Stmt[], b: Bindings, env: MatchEnv): boolean {
  const k = ts.findIndex((t) => stmtPlaceholder(t) !== null);
  if (k < 0) {
    if (ts.length !== ss.length) return false;
    return ts.every((t, i) => matchStmt(tpl, t, ss[i], b, env));
  }
  const after = ts.length - k - 1;
  if (ss.length < k + after) return false;
  for (let i = 0; i < k; i++) if (!matchStmt(tpl, ts[i], ss[i], b, env)) return false;
  for (let i = 0; i < after; i++) if (!matchStmt(tpl, ts[k + 1 + i], ss[ss.length - after + i], b, env)) return false;
  const middle = ss.slice(k, ss.length - after);
  b.stmts.set(stmtPlaceholder(ts[k])!, middle.length === 1 && middle[0].kind === "Pass" ? [] : middle);
  return true;
}

function matchStmt(tpl: Template, t: Stmt, s: Stmt, b: Bindings, env: MatchEnv): boolean {
  if (t.kind !== s.kind) return false;
  b.score++;
  switch (t.kind) {
    case "Expr": return matchExpr(tpl, t.value, (s as typeof t).value, b, env);
    case "Assign": {
      const ss = s as typeof t;
      if (ss.targets.length !== t.targets.length) return false;
      return t.targets.every((x, i) => matchExpr(tpl, x, ss.targets[i], b, env)) && matchExpr(tpl, t.value, ss.value, b, env);
    }
    case "AugAssign": {
      const ss = s as typeof t;
      return ss.op === t.op && matchExpr(tpl, t.target, ss.target, b, env) && matchExpr(tpl, t.value, ss.value, b, env);
    }
    case "If": case "While": {
      const ss = s as typeof t;
      return matchExpr(tpl, t.test, ss.test, b, env) && matchStmts(tpl, t.body, ss.body, b, env) && matchStmts(tpl, t.orelse, ss.orelse, b, env);
    }
    case "For": {
      const ss = s as typeof t;
      return matchExpr(tpl, t.target, ss.target, b, env) && matchExpr(tpl, t.iter, ss.iter, b, env) &&
        matchStmts(tpl, t.body, ss.body, b, env) && matchStmts(tpl, t.orelse, ss.orelse, b, env);
    }
    case "Return": {
      const ss = s as typeof t;
      return !t.value || !ss.value ? !t.value && !ss.value : matchExpr(tpl, t.value, ss.value, b, env);
    }
    case "Break": case "Continue": return true;
    case "Global": return t.names.join() === (s as typeof t).names.join();
    case "Import": case "ImportFrom": return dump(t, tpl.source) === dump(s, env.source);
    default: return false;
  }
}

/** Every template matching `e`, best first. */
export function matchExprAll(cands: Template[], e: Expr, env: MatchEnv): { tpl: Template; b: Bindings }[] {
  const out: { tpl: Template; b: Bindings }[] = [];
  for (const tpl of cands) {
    const b = newBindings();
    if (matchExpr(tpl, tpl.expr!, e, b, env)) out.push({ tpl, b });
  }
  return out.sort((x, y) => Number(y.tpl.inToolbox) - Number(x.tpl.inToolbox) || y.b.score - x.b.score);
}

/** Every template matching statements `ss` exactly (one template statement per source statement), best first. */
export function matchStmtsAll(cands: Template[], ss: Stmt[], env: MatchEnv): { tpl: Template; b: Bindings }[] {
  const out: { tpl: Template; b: Bindings }[] = [];
  for (const tpl of cands) {
    const n = tpl.stmts!.length;
    if (n > ss.length) continue;
    const b = newBindings();
    if (matchStmts(tpl, tpl.stmts!, ss.slice(0, n), b, env)) out.push({ tpl, b });
  }
  return out.sort((x, y) => y.tpl.stmts!.length - x.tpl.stmts!.length || Number(y.tpl.inToolbox) - Number(x.tpl.inToolbox) || y.b.score - x.b.score);
}
