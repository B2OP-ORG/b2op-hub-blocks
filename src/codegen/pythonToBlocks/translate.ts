// Python → Blocks translation: statements and expressions are matched
// against the generator templates (see templates.ts); control flow, hats,
// procedures, literals and variables are built here. Anything without a
// block equivalent is kept verbatim in a raw block, so nothing is lost.

import { AUG_ASSIGN } from "../../blocks/generators/variables";
import { DEVICE_CLASS, DEVICE_VAR_NAMES, type DeviceKind, type Port, devVar } from "../../blocks/setup";
import { findSceneWidget, sceneList } from "../../scene/registry";
import { eventArgs } from "../../scene/model";
import { type Expr, type Module, type Stmt, dump, exprText, stmtText } from "./ast";
import { chain, walkSpecs } from "./helpers";
import { type Bindings, type MatchEnv, matchExprAll, matchStmtsAll } from "./match";
import { tokenize } from "./parser";
import { type Template, type TemplateSet, exprSig, getTemplates, lookupKeys, stmtSig } from "./templates";
import type { BlockSpec, ButtonHat, NetHat, SceneHat, Translation } from "./types";
import { NET_HANDLER_PARAMS } from "../../blocks/defs/net";

const CLASS_TO_KIND = Object.fromEntries(Object.entries(DEVICE_CLASS).map(([k, c]) => [c, k as DeviceKind])) as Record<string, DeviceKind>;
const BUTTONS = new Set(["center", "up", "down", "left", "right"]);
const LITERALS = new Set(["math_number", "text", "logic_boolean", "color_literal"]);
const LOOP_TYPES = new Set(["controls_whileUntil", "controls_for", "controls_forEach", "controls_repeat_ext"]);

interface Proc {
  params: string[];
  returns: boolean;
}

/** A loop whose body may need a `don't update screen` marker once LVGL use is known. */
interface LoopFix {
  spec: BlockSpec;
  input: string;
  hasUpdate: boolean;
}

export interface Ctx {
  src: string;
  tpl: TemplateSet;
  env: MatchEnv;
  /** Names that may become workspace variables. */
  variableNames: Set<string>;
  /** Workspace variables in use. */
  vars: Set<string>;
  /** Variable → its Blockly type, for variables a typed field uses (NeoPixel strips). */
  varTypes: Map<string, string>;
  /** Function name → its local variables. */
  fnLocals: Map<string, Set<string>>;
  /** `global` names declared in the function being translated (null at module level). */
  globals: Set<string> | null;
  procs: Map<string, Proc>;
  /** Identifier → occurrences in the whole source. */
  nameCounts: Map<string, number>;
  loopFixes: LoopFix[];
  /** Expression translations (children are shared by competing parent matches). */
  memo: Map<Expr, Built>;
  /** Source has `import lvgl`: loops get `lv.timer_handler()` added. */
  lvgl: boolean;
}

// ---------------------------------------------------------------------------
// Entry
// ---------------------------------------------------------------------------

export interface ModuleTranslation extends Omit<Translation, "forever"> {
  /** `repeat forever` hat spec (its DO input holds the chain). */
  foreverHat?: BlockSpec;
  /** Imports and generator-made definitions: re-added only if regeneration lacks them. */
  preamble: Stmt[];
  /** Device-handle alias statements (kept only if raw code still uses the alias). */
  aliasStmts: Map<string, Stmt[]>;
  ctx: Ctx;
}

export function translateModule(mod: Module): ModuleTranslation {
  const src = mod.source;
  const tpl = getTemplates();
  const nameCounts = new Map<string, number>();
  for (const t of tokenize(src)) if (t.type === "NAME") nameCounts.set(t.value, (nameCounts.get(t.value) ?? 0) + 1);

  const body = mod.body;
  const importNames = new Set<string>();
  for (const s of walkStmts(body)) {
    if (s.kind === "Import") for (const a of s.names) importNames.add(a.asname ?? a.name.split(".")[0]);
    if (s.kind === "ImportFrom") for (const a of s.names) importNames.add(a.asname ?? a.name);
  }

  // Device handles: generated (`motor_a = hub.ports.A.device(devices.encoder_motor)`),
  // user aliases (`m = hub.ports.A.device(devices.encoder_motor)`) and the
  // older generated form (`dev_a = hub.ports.A.device()` + isinstance guard).
  const aliases = new Map<string, string>();
  const aliasStmts = new Map<string, Stmt[]>();
  const assignCounts = countAssignments(body);
  const legacy = new Map<string, Port>();
  for (const s of body) {
    if (s.kind !== "Assign" || s.targets.length !== 1 || s.targets[0].kind !== "Name") continue;
    const name = s.targets[0].id;
    if ((assignCounts.get(name) ?? 0) !== 1) continue;
    const d = deviceCall(s.value);
    if (!d) continue;
    if (d.kind) {
      const canon = devVar(d.port, d.kind);
      if (name !== canon) {
        aliases.set(name, canon);
        aliasStmts.set(name, [s]);
      }
    } else legacy.set(name, d.port);
  }
  for (const s of body) {
    const g = legacyGuard(s, src);
    if (!g) continue;
    const port = legacy.get(g.name);
    if (!port) continue;
    aliases.set(g.name, devVar(port, g.kind));
    const assign = body.find((x) => x.kind === "Assign" && x.targets[0]?.kind === "Name" && x.targets[0].id === g.name)!;
    aliasStmts.set(g.name, [assign, s]);
  }

  // Procedures, button / scene hats.
  const scenes = new Map(sceneList().map((sc) => [sc.module, sc]));
  const sceneRegs = new Map<string, { module: string; widget: string; stmt: Stmt }>();
  for (const s of body) {
    if (s.kind !== "Expr" || s.value.kind !== "Call") continue;
    const c = s.value;
    if (c.func.kind !== "Attribute" || c.func.attr !== "on" || c.func.value.kind !== "Name" || c.args.length !== 2 || c.keywords.length) continue;
    const [w, h] = c.args;
    const module = c.func.value.id;
    if (w.kind !== "Str" || h.kind !== "Name" || !scenes.has(module) || !findSceneWidget(module, w.value)) continue;
    if (sceneRegs.has(h.id)) continue;
    sceneRegs.set(h.id, { module, widget: w.value, stmt: s });
  }
  const defNames = new Set<string>();
  const procs = new Map<string, Proc>();
  for (const s of body) {
    if (s.kind !== "FunctionDef") continue;
    defNames.add(s.name);
    if (s.decorators.length || sceneRegs.has(s.name)) continue;
    if (DEVICE_VAR_NAMES.includes(s.name) || isReserved(s.name)) continue;
    // Helper functions the generator writes itself (e.g. `math_mean`).
    if (tpl.knownDefs.has(dump(s, src))) continue;
    const last = s.body.filter((x) => x.kind !== "Comment").pop();
    procs.set(s.name, { params: s.params, returns: last?.kind === "Return" && !!last.value });
  }

  const variableNames = new Set<string>();
  for (const s of walkStmts(body)) {
    const add = (e: Expr) => {
      if (e.kind === "Name") variableNames.add(e.id);
      else if (e.kind === "Tuple" || e.kind === "List") e.elts.forEach(add);
    };
    if (s.kind === "Assign") s.targets.forEach(add);
    else if (s.kind === "AugAssign") add(s.target);
    else if (s.kind === "For") add(s.target);
    else if (s.kind === "Global") s.names.forEach((n) => variableNames.add(n));
    else if (s.kind === "FunctionDef" && procs.has(s.name)) s.params.forEach((n) => variableNames.add(n));
  }
  for (const n of [...importNames, ...defNames, ...aliases.keys(), ...legacy.keys(), ...DEVICE_VAR_NAMES]) variableNames.delete(n);
  for (const n of [...variableNames]) if (isReserved(n)) variableNames.delete(n);
  // A procedure's parameters must be workspace variables.
  for (const [name, p] of procs) if (p.params.some((n) => !variableNames.has(n))) procs.delete(name);

  // Imported aliases (`import time as t`, `from time import sleep`) match
  // blocks as the full name, as long as nothing reassigns them.
  const modAliases = new Map<string, string>();
  for (const s of body) {
    if (s.kind === "Import") {
      for (const a of s.names) if (a.asname && a.asname !== a.name) modAliases.set(a.asname, a.name);
    } else if (s.kind === "ImportFrom" && !s.module.startsWith(".")) {
      for (const a of s.names) if (a.name !== "*") modAliases.set(a.asname ?? a.name, `${s.module}.${a.name}`);
    }
  }
  for (const n of [...modAliases.keys()]) if ((assignCounts.get(n) ?? 0) > 0 || defNames.has(n)) modAliases.delete(n);

  const ctx: Ctx = {
    src,
    tpl,
    env: { aliases, modAliases, source: src },
    variableNames,
    vars: new Set(),
    varTypes: new Map(),
    globals: null,
    fnLocals: functionLocals(body),
    procs,
    nameCounts,
    loopFixes: [],
    memo: new Map(),
    lvgl: importNames.has("lv") || [...walkStmts(body)].some((s) => s.kind === "Import" && s.names.some((a) => a.name === "lvgl")),
  };

  // Split the top level.
  const preamble: Stmt[] = [];
  const varDecls: Stmt[] = [];
  const mainStmts: Stmt[] = [];
  const buttonHats: ButtonHat[] = [];
  const sceneHats: SceneHat[] = [];
  const netHats: NetHat[] = [];
  const procedures: BlockSpec[] = [];
  const aliasSet = new Set([...aliasStmts.values()].flat());
  const sceneRegStmts = new Set([...sceneRegs.values()].map((r) => r.stmt));
  let inPreamble = true;
  /** Stand-in hat holding the forever chain while loop fixes may still append to it. */
  let foreverHat: BlockSpec | undefined;
  const lastCode = lastIndex(body, (s) => s.kind !== "Comment");

  body.forEach((s, i) => {
    if (s.kind === "Import" || s.kind === "ImportFrom") {
      if (s.comments.length) mainStmts.push(commentOnly(s));
      preamble.push(s);
      return;
    }
    if (aliasSet.has(s) || sceneRegStmts.has(s)) return;
    if (s.kind === "Comment" && s.comments.every((c) => /^WARN: port [A-D] used as/.test(c))) return;
    const canon = dump(s, src);
    if (tpl.knownDefs.has(canon) && s.kind !== "FunctionDef") {
      if (s.comments.length) mainStmts.push(commentOnly(s));
      preamble.push(s);
      return;
    }
    if (inPreamble && s.kind === "Assign" && s.targets.length === 1 && s.targets[0].kind === "Name" &&
        s.value.kind === "Const" && s.value.value === "None" && variableNames.has(s.targets[0].id) && !s.comments.length && !s.trailing) {
      // Blockly declares the variables it uses this way (re-added if unused).
      ctx.vars.add(s.targets[0].id);
      varDecls.push(s);
      return;
    }
    if (inPreamble && s.kind === "Expr" && s.value.kind === "Call" && s.value.func.kind === "Attribute" &&
        s.value.func.attr === "setMode" && s.value.func.value.kind === "Name" && legacy.has(s.value.func.value.id)) {
      // Older generated device setup.
      return;
    }
    if (s.kind === "FunctionDef") {
      const def = s;
      if (tpl.knownDefs.has(canon)) { preamble.push(def); return; }
      const hat = buttonHat(def, ctx);
      if (hat) { buttonHats.push(hat); return; }
      const nh = netHat(def, ctx);
      if (nh) { netHats.push(nh); return; }
      const reg = sceneRegs.get(def.name);
      const sh = reg && sceneHat(def, reg.module, reg.widget, ctx);
      if (sh) { sceneHats.push(sh); return; }
      if (reg) mainStmts.push(reg.stmt);
      const p = procs.has(def.name) && procedure(def, ctx);
      if (p) { procedures.push(p); return; }
      procs.delete(def.name);
      mainStmts.push(def);
      return;
    }
    if (i === lastCode && s.kind === "While") {
      const fb = foreverBody(s, ctx);
      if (fb) {
        foreverHat = loopBody({ type: "program_forever" }, fb, ctx);
        return;
      }
    }
    if (s.kind !== "Comment") inPreamble = false;
    mainStmts.push(s);
  });

  const main = translateBody(mainStmts, ctx);
  return { main, foreverHat, buttonHats, sceneHats, netHats, procedures, variables: [], preamble: [...preamble, ...varDecls], aliasStmts, ctx };
}

// ---------------------------------------------------------------------------
// Top-level helpers
// ---------------------------------------------------------------------------

function* walkStmts(stmts: Stmt[]): Generator<Stmt> {
  for (const s of stmts) {
    yield s;
    if (s.kind === "If" || s.kind === "While" || s.kind === "For") {
      yield* walkStmts(s.body);
      yield* walkStmts(s.orelse);
    } else if (s.kind === "FunctionDef") yield* walkStmts(s.body);
  }
}

function countAssignments(body: Stmt[]): Map<string, number> {
  const out = new Map<string, number>();
  const add = (e: Expr) => {
    if (e.kind === "Name") out.set(e.id, (out.get(e.id) ?? 0) + 1);
    else if (e.kind === "Tuple" || e.kind === "List") e.elts.forEach(add);
  };
  for (const s of walkStmts(body)) {
    if (s.kind === "Assign") s.targets.forEach(add);
    else if (s.kind === "AugAssign" || s.kind === "For") add(s.kind === "For" ? s.target : s.target);
    else if (s.kind === "FunctionDef") s.params.forEach((p) => out.set(p, (out.get(p) ?? 0) + 1));
  }
  return out;
}

function lastIndex<T>(xs: T[], pred: (x: T) => boolean): number {
  for (let i = xs.length - 1; i >= 0; i--) if (pred(xs[i])) return i;
  return -1;
}

/** `hub.ports.X.device(devices.cls)` / `hub.ports.X.device()`. */
function deviceCall(e: Expr): { port: Port; kind: DeviceKind | null } | null {
  if (e.kind !== "Call" || e.keywords.length || e.args.length > 1) return null;
  const f = e.func;
  if (f.kind !== "Attribute" || f.attr !== "device") return null;
  const p = f.value;
  if (p.kind !== "Attribute" || !/^[A-D]$/.test(p.attr) || p.value.kind !== "Attribute" || p.value.attr !== "ports" ||
      p.value.value.kind !== "Name" || p.value.value.id !== "hub") return null;
  const port = p.attr as Port;
  if (!e.args.length) return { port, kind: null };
  const a = e.args[0];
  const cls = a.kind === "Attribute" && a.value.kind === "Name" && a.value.id === "devices" ? a.attr
    : a.kind === "Attribute" && a.value.kind === "Attribute" && a.value.attr === "devices" && a.value.value.kind === "Name" && a.value.value.id === "lpf2" ? a.attr
    : null;
  const kind = cls ? CLASS_TO_KIND[cls] : undefined;
  return kind ? { port, kind } : null;
}

/** Older generated guard: `if not isinstance(dev_a, devices.cls):` + `raise TypeError(...)`. */
function legacyGuard(s: Stmt, src: string): { name: string; kind: DeviceKind } | null {
  if (s.kind !== "If" || s.orelse.length || s.body.length !== 1) return null;
  const t = s.test;
  if (t.kind !== "UnaryOp" || t.op !== "not" || t.operand.kind !== "Call") return null;
  const c = t.operand;
  if (c.func.kind !== "Name" || c.func.id !== "isinstance" || c.args.length !== 2) return null;
  const [v, cls] = c.args;
  if (v.kind !== "Name" || cls.kind !== "Attribute" || cls.value.kind !== "Name" || cls.value.id !== "devices") return null;
  const kind = CLASS_TO_KIND[cls.attr] ?? (cls.attr === "motor" ? "motor" : undefined);
  if (!kind) return null;
  const b = s.body[0];
  if (b.kind !== "Raw" || !/^raise TypeError\(/.test(stmtText(src, b))) return null;
  return { name: v.id, kind };
}

function isVar(ctx: Ctx, name: string): boolean {
  return ctx.variableNames.has(name);
}

/**
 * A function's body. The generator declares `global` for the variables its
 * blocks assign, except the function's locals (kept on the hat / procedure
 * block, see functionData); a source `global` naming anything else
 * (assigned only in raw code) is kept as a raw line at the top.
 */
function functionBody(ctx: Ctx, stmts: Stmt[]): BlockSpec | undefined {
  const outer = ctx.globals;
  ctx.globals = new Set();
  try {
    const c = translateBody(stmts, ctx);
    const written = new Set<string>();
    for (const b of walkSpecs(c)) {
      if (b.type === "variables_get" || b.type === "raw_python") continue;
      for (const v of Object.values(b.fields ?? {})) {
        if (v && typeof v === "object" && typeof (v as { id?: unknown }).id === "string") written.add((v as { id: string }).id);
      }
    }
    const rest = [...ctx.globals].filter((n) => !written.has(n));
    if (!rest.length) return c;
    const g: BlockSpec = { type: "raw_python", data: `global ${rest.join(", ")}` };
    if (c?.type === "raw_python" && !c.icons) {
      c.data = `${g.data}\n${c.data}`;
      return c;
    }
    return chain(c ? [g, c] : [g]);
  } finally {
    ctx.globals = outer;
  }
}

/** Hat / procedure `data`: the source function name and its local variables. */
function functionData(ctx: Ctx, def: Stmt & { kind: "FunctionDef" }, withName: boolean): string | undefined {
  const locals = [...(ctx.fnLocals.get(def.name) ?? [])].filter((n) => ctx.vars.has(n));
  if (!withName && !locals.length) return undefined;
  return JSON.stringify({ ...(withName ? { name: def.name } : {}), ...(locals.length ? { locals } : {}) });
}

/**
 * Local variables of each top-level function: names it assigns without a
 * `global` declaration (parameters aside). They become workspace variables
 * like any other, but the function keeps them local (no `global` for them),
 * exactly as in the source.
 */
function functionLocals(body: Stmt[]): Map<string, Set<string>> {
  const out = new Map<string, Set<string>>();
  for (const d of body) {
    if (d.kind !== "FunctionDef") continue;
    const declared = new Set<string>();
    const assigned = new Set<string>();
    const add = (e: Expr) => {
      if (e.kind === "Name") assigned.add(e.id);
      else if (e.kind === "Tuple" || e.kind === "List") e.elts.forEach(add);
    };
    for (const s of walkStmts(d.body)) {
      if (s.kind === "Global") s.names.forEach((n) => declared.add(n));
      else if (s.kind === "Assign") s.targets.forEach(add);
      else if (s.kind === "AugAssign") add(s.target);
      else if (s.kind === "For") add(s.target);
    }
    out.set(d.name, new Set([...assigned].filter((n) => !declared.has(n) && !d.params.includes(n))));
  }
  return out;
}

/** Python's and the generator's reserved words can't be variables (Blockly would rename them). */
function isReserved(name: string): boolean {
  return RESERVED.has(name);
}
const RESERVED = new Set([
  "False", "None", "True", "and", "as", "assert", "break", "class", "continue", "def", "del", "elif", "else", "except",
  "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise",
  "return", "try", "while", "with", "yield", "print", "len", "range", "str", "int", "float", "list", "dict", "abs",
  "min", "max", "sum", "round", "math", "random", "time", "hub", "lpf2", "devices", "lv", "remote", "machine", "leds",
  "_scr", "ev_index", "ev_text", "ev_value", ...NET_HANDLER_PARAMS,
]);

function commentOnly(s: Stmt): Stmt {
  return { kind: "Comment", start: s.start, end: s.start, indent: 0, comments: s.comments };
}

/** Body of a final `while True:` that is the `repeat forever` hat's loop, else null. */
function foreverBody(s: Stmt & { kind: "While" }, ctx: Ctx): Stmt[] | null {
  if (s.test.kind !== "Const" || s.test.value !== "True" || s.orelse.length || s.comments.length || s.trailing) return null;
  if (hasLoopExit(s.body)) return null;
  const code = s.body.filter((x) => x.kind !== "Comment");
  const tail = code[code.length - 1];
  if (!tail) return null;
  if (isCall(tail, "time", "sleep_ms") && tail.kind === "Expr" && tail.value.kind === "Call" &&
      tail.value.args.length === 1 && tail.value.args[0].kind === "Num" && tail.value.args[0].value === 10 && !tail.comments.length && !tail.trailing) {
    return s.body.filter((x) => x !== tail);
  }
  if (isCall(tail, "time", "sleep")) return s.body;
  // LVGL adds its screen update after a final `wait`.
  const prev = code[code.length - 2];
  if (ctx.lvgl && isCall(tail, "lv", "timer_handler") && prev && isCall(prev, "time", "sleep") && !tail.comments.length) {
    return s.body.filter((x) => x !== tail);
  }
  return null;
}

function isCall(s: Stmt, obj: string, attr: string): boolean {
  if (s.kind !== "Expr" || s.value.kind !== "Call") return false;
  const f = s.value.func;
  return f.kind === "Attribute" && f.attr === attr && f.value.kind === "Name" && f.value.id === obj;
}

/** `break` / `continue` that would leave this loop (not one nested in it). */
function hasLoopExit(stmts: Stmt[]): boolean {
  for (const s of stmts) {
    if (s.kind === "Break" || s.kind === "Continue") return true;
    if (s.kind === "If" && (hasLoopExit(s.body) || hasLoopExit(s.orelse))) return true;
    if (s.kind === "Raw" && s.exits) return true;
  }
  return false;
}

function hasScreenUpdate(body: Stmt[]): boolean {
  return body.some((s) => isCall(s, "lv", "timer_handler"));
}

function buttonHat(def: Stmt & { kind: "FunctionDef" }, ctx: Ctx): ButtonHat | null {
  if (def.decorators.length !== 1 || def.params.length) return null;
  const d = def.decorators[0];
  if (d.kind !== "Call" || d.args.length !== 1 || d.keywords.length || d.args[0].kind !== "Str") return null;
  const f = d.func;
  if (f.kind !== "Attribute" || f.attr !== "on" || f.value.kind !== "Attribute" || f.value.attr !== "buttons" ||
      f.value.value.kind !== "Name" || f.value.value.id !== "hub") return null;
  const btn = d.args[0].value;
  // The generator renames the handler: only when nothing else refers to it.
  if (!BUTTONS.has(btn)) return null;
  const c = functionBody(ctx, def.body);
  return { btn, data: functionData(ctx, def, true), chain: withComments(c, def.comments, def.trailing) };
}

/** `@hub.net.on("name")` + `def f(msg_value, msg_sender):` → "when I receive message". */
function netHat(def: Stmt & { kind: "FunctionDef" }, ctx: Ctx): NetHat | null {
  if (def.decorators.length !== 1 || def.params.join() !== NET_HANDLER_PARAMS.join()) return null;
  const d = def.decorators[0];
  if (d.kind !== "Call" || d.args.length !== 1 || d.keywords.length || d.args[0].kind !== "Str") return null;
  const f = d.func;
  if (f.kind !== "Attribute" || f.attr !== "on" || f.value.kind !== "Attribute" || f.value.attr !== "net" ||
      f.value.value.kind !== "Name" || f.value.value.id !== "hub") return null;
  const msg = d.args[0].value;
  if (!msg) return null;
  const c = functionBody(ctx, def.body);
  return { msg, data: functionData(ctx, def, true), chain: withComments(c, def.comments, def.trailing) };
}

function sceneHat(def: Stmt & { kind: "FunctionDef" }, module: string, widget: string, ctx: Ctx): SceneHat | null {
  const kind = findSceneWidget(module, widget)?.kind;
  if (!kind || def.decorators.length) return null;
  const expected = eventArgs(kind).map((a) => `ev_${a}`);
  if (def.params.join() !== expected.join()) return null;
  let body = def.body;
  // Prelude lines defining the event reporters this widget doesn't pass.
  body = body.filter((s) => !(s.kind === "Assign" && s.targets.length === 1 && s.targets[0].kind === "Name" &&
    /^ev_(index|text|value)$/.test(s.targets[0].id) && !expected.includes(s.targets[0].id)));
  const c = functionBody(ctx, body);
  return { widget: `${module}.${widget}`, data: functionData(ctx, def, true), chain: withComments(c, def.comments, def.trailing) };
}

function procedure(def: Stmt & { kind: "FunctionDef" }, ctx: Ctx): BlockSpec | null {
  const p = ctx.procs.get(def.name)!;
  if (p.params.some((n) => !ctx.variableNames.has(n))) return null;
  for (const n of p.params) ctx.vars.add(n);
  let body = def.body;
  const spec: BlockSpec = {
    type: p.returns ? "procedures_defreturn" : "procedures_defnoreturn",
    fields: { NAME: def.name },
    extraState: p.params.length ? { params: p.params.map((n) => ({ name: n, id: n })) } : undefined,
    inputs: {},
  };
  if (p.returns) {
    const i = lastIndex(body, (s) => s.kind !== "Comment");
    const ret = body[i] as Stmt & { kind: "Return" };
    body = body.filter((_, k) => k !== i);
    spec.inputs!.RETURN = valueInput(translateExpr(ret.value!, ctx));
  }
  const c = functionBody(ctx, body);
  if (c) spec.inputs!.STACK = { block: c };
  if (!spec.extraState) delete spec.extraState;
  const data = functionData(ctx, def, false);
  if (data) spec.data = data;
  return withComments(spec, def.comments, def.trailing)!;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

function raw(text: string): BlockSpec {
  return { type: "raw_python", data: text };
}

function rawStmt(s: Stmt, ctx: Ctx): BlockSpec {
  const lines = s.comments.map((c) => (c ? `# ${c}` : "#"));
  if (s.kind !== "Comment") lines.push(stmtText(ctx.src, s));
  return raw(lines.join("\n"));
}

function withComments(spec: BlockSpec | undefined, comments: string[], trailing?: string): BlockSpec | undefined {
  if (!spec) return spec;
  const all = [...comments];
  if (trailing !== undefined) all.push(trailing);
  if (!all.length) return spec;
  if (spec.type === "raw_python") {
    spec.data = [...comments.map((c) => (c ? `# ${c}` : "#")), spec.data ?? ""].join("\n");
    if (trailing !== undefined) spec.data += `  # ${trailing}`;
    return spec;
  }
  const prev = spec.icons?.comment?.text;
  spec.icons = { comment: { text: prev ? `${all.join("\n")}\n${prev}` : all.join("\n"), pinned: false } };
  return spec;
}

/** Blocks nothing can follow (no next connection): `break` / `continue`, `quit the program`. */
export function endsChain(spec: BlockSpec, ctx: Ctx): boolean {
  return spec.type === "controls_flow_statements" || ctx.tpl.noNext.has(spec.type);
}

export function translateBody(stmts: Stmt[], ctx: Ctx): BlockSpec | undefined {
  const specs: BlockSpec[] = [];
  /** The statements each spec was made from. */
  const origins: Stmt[][] = [];
  const push = (b: BlockSpec, from: Stmt[]) => {
    let prev = specs[specs.length - 1];
    if (prev && endsChain(prev, ctx)) {
      // Code after `break` (or the like) has no place below its block: the block stays as
      // written Python, which may be followed.
      specs.pop();
      const src = origins.pop()!;
      push(raw(src.map((x) => rawStmt(x, ctx).data).join("\n")), src);
      prev = specs[specs.length - 1];
    }
    if (b.type === "raw_python" && prev?.type === "raw_python" && !prev.icons && !b.icons) {
      prev.data = `${prev.data}\n${b.data}`;
      origins[origins.length - 1].push(...from);
    } else {
      specs.push(b);
      origins.push([...from]);
    }
  };
  for (let i = 0; i < stmts.length; ) {
    const s = stmts[i];
    if (s.kind === "Comment") { push(rawStmt(s, ctx), [s]); i++; continue; }
    if (s.kind === "Pass" && !s.comments.length && !s.trailing) { i++; continue; }
    // Multi-statement templates (e.g. LVGL widgets).
    const multi = tryStmtTemplates(stmts.slice(i), ctx, true);
    if (multi) {
      const n = multi.count;
      const trailing = stmts.slice(i, i + n).map((x) => x.trailing).filter((x) => x !== undefined) as string[];
      push(withComments(multi.spec, s.comments, trailing.length ? trailing.join(" ") : undefined)!, stmts.slice(i, i + n));
      i += n;
      continue;
    }
    const b = translateStmt(s, ctx);
    if (b) push(b.type === "raw_python" ? b : withComments(b, s.comments, s.trailing)!, [s]);
    i++;
  }
  return chain(specs);
}

function translateStmt(s: Stmt, ctx: Ctx): BlockSpec | null {
  switch (s.kind) {
    case "Global":
      // The generator writes the `global` a function needs (see functionBody);
      // at module level it does nothing.
      if (s.names.every((n) => ctx.variableNames.has(n)) && !s.comments.length && s.trailing === undefined) {
        for (const n of s.names) ctx.globals?.add(n);
        return null;
      }
      return rawStmt(s, ctx);
    case "Raw": case "Comment": case "Import": case "ImportFrom": case "FunctionDef": case "Return":
      return rawStmt(s, ctx);
    case "Pass":
      return rawStmt(s, ctx);
    case "Break": case "Continue":
      return { type: "controls_flow_statements", fields: { FLOW: s.kind === "Break" ? "BREAK" : "CONTINUE" } };
    case "Expr": {
      const v = s.value;
      if (v.kind === "Call" && v.func.kind === "Name" && ctx.procs.has(v.func.id) && !ctx.procs.get(v.func.id)!.returns) {
        const call = procCall(v, ctx, "procedures_callnoreturn");
        if (call) return call;
      }
      return tryStmtTemplates([s], ctx, false)?.spec ?? rawStmt(s, ctx);
    }
    case "Assign": {
      const t = tryStmtTemplates([s], ctx, false);
      if (t) return t.spec;
      const target = s.targets[0];
      if (s.targets.length === 1 && target.kind === "Name" && isVar(ctx, target.id)) {
        ctx.vars.add(target.id);
        return { type: "variables_set", fields: { VAR: { id: target.id } }, inputs: { VALUE: valueInput(translateExpr(s.value, ctx)) } };
      }
      return rawStmt(s, ctx);
    }
    case "AugAssign": {
      const t = tryStmtTemplates([s], ctx, false);
      if (t) return t.spec;
      const ops: Record<string, string> = { "+": "ADD", "-": "MINUS", "*": "MULTIPLY", "/": "DIVIDE", "**": "POWER" };
      if (s.target.kind !== "Name" || !isVar(ctx, s.target.id) || (!ops[s.op] && s.op !== "%")) return rawStmt(s, ctx);
      ctx.vars.add(s.target.id);
      const get: BlockSpec = { type: "variables_get", fields: { VAR: { id: s.target.id } } };
      const rhs = checkedInput(s.value, ctx, ["Number"]);
      const value: BlockSpec = s.op === "%"
        ? { type: "math_modulo", inputs: { DIVIDEND: { block: get }, DIVISOR: rhs } }
        : { type: "math_arithmetic", fields: { OP: ops[s.op] }, inputs: { A: { block: get }, B: rhs } };
      return { type: "variables_set", data: AUG_ASSIGN, fields: { VAR: { id: s.target.id } }, inputs: { VALUE: { block: value } } };
    }
    case "If": return tryStmtTemplates([s], ctx, false)?.spec ?? translateIf(s, ctx);
    case "While": {
      const t = tryStmtTemplates([s], ctx, false);
      if (t) return t.spec;
      if (s.orelse.length) return rawStmt(s, ctx);
      const until = s.test.kind === "UnaryOp" && s.test.op === "not";
      const test = until ? (s.test as Expr & { kind: "UnaryOp" }).operand : s.test;
      const spec: BlockSpec = { type: "controls_whileUntil", fields: { MODE: until ? "UNTIL" : "WHILE" }, inputs: { BOOL: checkedInput(test, ctx, ["Boolean"]) } };
      return loopBody(spec, s.body, ctx);
    }
    case "For": return tryStmtTemplates([s], ctx, false)?.spec ?? translateFor(s, ctx);
  }
}

function loopBody(spec: BlockSpec, body: Stmt[], ctx: Ctx): BlockSpec {
  const c = translateBody(body, ctx);
  if (c) spec.inputs = { ...spec.inputs, DO: { block: c } };
  ctx.loopFixes.push({ spec, input: "DO", hasUpdate: hasScreenUpdate(body) });
  return spec;
}

function translateIf(s: Stmt & { kind: "If" }, ctx: Ctx): BlockSpec {
  const inputs: NonNullable<BlockSpec["inputs"]> = {};
  let cur: Stmt & { kind: "If" } = s;
  let n = 0;
  let hasElse = false;
  for (;;) {
    inputs[`IF${n}`] = checkedInput(cur.test, ctx, ["Boolean"]);
    const body = translateBody(cur.body, ctx);
    if (body) inputs[`DO${n}`] = { block: body };
    n++;
    const o = cur.orelse;
    if (o.length === 1 && o[0].kind === "If" && o[0].elif) { cur = o[0]; continue; }
    if (o.length) {
      hasElse = true;
      const e = translateBody(o, ctx);
      if (e) inputs.ELSE = { block: e };
    }
    break;
  }
  const spec: BlockSpec = { type: "controls_if", inputs };
  if (n > 1 || hasElse) spec.extraState = { ...(n > 1 ? { elseIfCount: n - 1 } : {}), ...(hasElse ? { hasElse: true } : {}) };
  return spec;
}

function intLit(e: Expr): number | null {
  if (e.kind === "Num" && Number.isInteger(e.value) && !/[.eE]/.test(e.raw)) return e.value;
  if (e.kind === "UnaryOp" && e.op === "-" && e.operand.kind === "Num") {
    const v = intLit(e.operand);
    return v === null ? null : -v;
  }
  return null;
}

/** The `range(...)` Blockly's controls_for writes for integer FROM / TO / BY. */
function blocklyRange(from: number, to: number, by: number): string {
  by = Math.abs(by);
  if (from <= to) {
    const stop = to + 1;
    let r = from === 0 && by === 1 ? `${stop}` : `${from}, ${stop}`;
    if (by !== 1) r += `, ${by}`;
    return r;
  }
  return `${from}, ${to - 1}, -${by}`;
}

function translateFor(s: Stmt & { kind: "For" }, ctx: Ctx): BlockSpec {
  if (s.orelse.length || s.target.kind !== "Name") return rawStmt(s, ctx);
  const v = s.target.id;
  const it = s.iter;
  if (it.kind === "Call" && it.func.kind === "Name" && it.func.id === "range" && !it.keywords.length && it.args.length >= 1 && it.args.length <= 3) {
    const nums = it.args.map(intLit);
    // `repeat N times` writes `for count in range(N)`.
    if (/^count\d*$/.test(v) && (ctx.nameCounts.get(v) ?? 0) === 1 && it.args.length === 1) {
      const a = it.args[0];
      const times = nums[0] !== null ? a
        : a.kind === "Call" && a.func.kind === "Name" && a.func.id === "int" && a.args.length === 1 && !a.keywords.length ? a.args[0] : null;
      if (times) return loopBody({ type: "controls_repeat_ext", inputs: { TIMES: checkedInput(times, ctx, ["Number"]) } }, s.body, ctx);
    }
    if (nums.every((n) => n !== null) && isVar(ctx, v)) {
      const [a, b, c] = nums as number[];
      const [start, stop, step] = it.args.length === 1 ? [0, a, 1] : [a, b, c ?? 1];
      if (step !== 0) {
        const to = step > 0 ? stop - 1 : stop + 1;
        // Only when Blockly writes the same range back (it iterates the same values then).
        const srcRange = it.args.map((x) => exprText(ctx.src, x).replace(/\s+/g, "")).join(",");
        if (blocklyRange(start, to, step).replace(/\s+/g, "") === srcRange && (step > 0 ? start <= to : start >= to)) {
          ctx.vars.add(v);
          const num = (n: number): { shadow: BlockSpec } => ({ shadow: { type: "math_number", fields: { NUM: n } } });
          return loopBody({ type: "controls_for", fields: { VAR: { id: v } }, inputs: { FROM: num(start), TO: num(to), BY: num(Math.abs(step)) } }, s.body, ctx);
        }
      }
    }
  }
  if (!isVar(ctx, v)) return rawStmt(s, ctx);
  ctx.vars.add(v);
  return loopBody({ type: "controls_forEach", fields: { VAR: { id: v } }, inputs: { LIST: checkedInput(it, ctx, ["Array"]) } }, s.body, ctx);
}

function procCall(c: Expr & { kind: "Call" }, ctx: Ctx, type: string): BlockSpec | null {
  const p = ctx.procs.get((c.func as Expr & { kind: "Name" }).id)!;
  if (c.keywords.length || c.args.length !== p.params.length) return null;
  const inputs: NonNullable<BlockSpec["inputs"]> = {};
  c.args.forEach((a, i) => { inputs[`ARG${i}`] = valueInput(translateExpr(a, ctx)); });
  return { type, extraState: { name: (c.func as Expr & { kind: "Name" }).id, params: p.params }, inputs };
}

/** Best statement-template match at the head of `ss` (multi = only templates of 2+ statements). */
function tryStmtTemplates(ss: Stmt[], ctx: Ctx, multi: boolean): { spec: BlockSpec; count: number } | null {
  const head = ss[0];
  if (!head) return null;
  const cands: Template[] = [];
  for (const k of lookupKeys(stmtSig(head))) {
    for (const t of ctx.tpl.index.get(`S|${k}`) ?? []) if ((t.stmts!.length > 1) === multi) cands.push(t);
  }
  if (!cands.length) return null;
  // Inner statements of a multi-statement match can't carry their own comments.
  let best: { spec: BlockSpec; count: number; rank: number[] } | null = null;
  for (const [i, m] of matchStmtsAll(cands, ss, ctx.env).entries()) {
    const n = m.tpl.stmts!.length;
    if (multi && ss.slice(1, n).some((x) => x.comments.length)) continue;
    if (!localsFree(m, ss.slice(0, n), ctx)) continue;
    const built = fromTemplate(m.tpl, m.b, ctx);
    if (!built || !built.ok) continue;
    const rank = [-n, built.exact ? 0 : 1, rawCount(built.spec), i];
    if (!best || less(rank, best.rank)) best = { spec: built.spec, count: n, rank };
  }
  return best && { spec: best.spec, count: best.count };
}

/** Generated names may be renamed: only when the source uses them nowhere else. */
function localsFree(m: { tpl: Template; b: Bindings }, ss: Stmt[], ctx: Ctx): boolean {
  if (!m.b.locals.size) return true;
  const span = ss.length ? ctx.src.slice(ss[0].start, ss[ss.length - 1].end) : "";
  const inSpan = new Map<string, number>();
  for (const t of tokenize(span)) if (t.type === "NAME") inSpan.set(t.value, (inSpan.get(t.value) ?? 0) + 1);
  for (const name of m.b.locals.values()) {
    if ((ctx.nameCounts.get(name) ?? 0) !== (inSpan.get(name) ?? 0)) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

interface Built {
  spec: BlockSpec;
  check: string[] | null;
}

function compatible(out: string[] | null, input: string[] | null): boolean {
  return !out || !input || out.some((c) => input.includes(c));
}

/** Value input holding `b` (literals as shadows). */
function valueInput(b: Built): { block?: BlockSpec; shadow?: BlockSpec } {
  return LITERALS.has(b.spec.type) ? { shadow: b.spec } : { block: b.spec };
}

/** Value input of type `check` for `e`: a raw expression when its block doesn't fit there. */
function checkedInput(e: Expr, ctx: Ctx, check: string[]): { block?: BlockSpec; shadow?: BlockSpec } {
  const b = translateExpr(e, ctx);
  return valueInput(compatible(b.check, check) ? b : rawExpr(e, ctx));
}

function rawExpr(e: Expr, ctx: Ctx): Built {
  return { spec: { type: "raw_python_expr", fields: { CODE: exprText(ctx.src, e).replace(/\s*\n\s*/g, " ") } }, check: null };
}

export function translateExpr(e: Expr, ctx: Ctx): Built {
  let hit = ctx.memo.get(e);
  if (!hit) {
    hit = translateExprUncached(e, ctx);
    ctx.memo.set(e, hit);
  }
  return hit;
}

function translateExprUncached(e: Expr, ctx: Ctx): Built {
  switch (e.kind) {
    case "Num": {
      if (/^0[xX]/.test(e.raw) && e.value <= 0xffffff) {
        return { spec: { type: "lvgl_hex_color", fields: { HEX: e.value.toString(16).padStart(6, "0").toUpperCase() } }, check: ["Number"] };
      }
      if (!/^0[xXbBoO]/.test(e.raw)) return { spec: { type: "math_number", fields: { NUM: e.value } }, check: ["Number"] };
      break;
    }
    case "Str":
      return { spec: { type: "text", fields: { TEXT: e.value } }, check: ["String"] };
    case "Const":
      if (e.value === "None") return { spec: { type: "logic_null" }, check: null };
      return { spec: { type: "logic_boolean", fields: { BOOL: e.value === "True" ? "TRUE" : "FALSE" } }, check: ["Boolean"] };
    case "UnaryOp":
      if (e.op === "-" && e.operand.kind === "Num" && !/^0[xXbBoO]/.test(e.operand.raw)) {
        return { spec: { type: "math_number", fields: { NUM: -e.operand.value } }, check: ["Number"] };
      }
      break;
    case "List": {
      const inputs: NonNullable<BlockSpec["inputs"]> = {};
      e.elts.forEach((x, i) => { inputs[`ADD${i}`] = valueInput(translateExpr(x, ctx)); });
      return { spec: { type: "lists_create_with", extraState: { itemCount: e.elts.length }, inputs }, check: ["Array"] };
    }
    case "Name":
      if (isVar(ctx, e.id)) {
        ctx.vars.add(e.id);
        return { spec: { type: "variables_get", fields: { VAR: { id: e.id } } }, check: null };
      }
      break;
    case "Call":
      if (e.func.kind === "Name" && ctx.procs.get(e.func.id)?.returns) {
        const call = procCall(e, ctx, "procedures_callreturn");
        if (call) return { spec: call, check: null };
      }
      break;
    case "Opaque": case "Tuple": case "Dict": case "Slice":
      return rawExpr(e, ctx);
  }
  const cands: Template[] = [];
  for (const k of lookupKeys(exprSig(e))) cands.push(...(ctx.tpl.index.get(`E|${k}`) ?? []));
  // Prefer a match the generator writes back exactly (anything else changes
  // the code), then the one leaving the least code raw, then one whose
  // inputs all fit; ties keep the matcher's order (toolbox blocks, then the
  // most specific pattern).
  let best: { res: Built; rank: number[] } | null = null;
  for (const [i, m] of matchExprAll(cands, e, ctx.env).entries()) {
    const built = fromTemplate(m.tpl, m.b, ctx);
    if (!built) continue;
    const rank = [built.exact ? 0 : 1, rawCount(built.spec), built.ok ? 0 : 1, i];
    if (!best || less(rank, best.rank)) best = { res: { spec: built.spec, check: m.tpl.outputCheck }, rank };
  }
  return best?.res ?? rawExpr(e, ctx);
}

/**
 * Block for a template match. `ok` is false when some input got a value of
 * the wrong type (that value then sits in a raw expression block); `exact`
 * is false when the generator will wrap an input the source left bare
 * (`print(x)` → `print(str(x))`).
 */
function fromTemplate(tpl: Template, b: Bindings, ctx: Ctx): { spec: BlockSpec; ok: boolean; exact: boolean } | null {
  const spec: BlockSpec = { type: tpl.type };
  const fields: Record<string, unknown> = { ...tpl.fields };
  for (const [name, kind] of tpl.fieldCaptures) {
    const v = b.fields.get(name);
    if (v === undefined) continue;
    if (kind === "variable") {
      if (!isVar(ctx, v)) return null;
      const type = tpl.varTypes.get(name) ?? "";
      // A typed field (NeoPixel strip) types its variable; plain fields take any type.
      const prev = ctx.varTypes.get(v);
      if (type && prev !== undefined && prev !== type) return null;
      ctx.vars.add(v);
      if (type) ctx.varTypes.set(v, type);
      fields[name] = { id: v };
    } else fields[name] = kind === "number" ? Number(v) : v;
  }
  if (Object.keys(fields).length) spec.fields = fields;
  if (tpl.extraState !== undefined) spec.extraState = tpl.extraState;
  let ok = true;
  let exact = true;
  const inputs: NonNullable<BlockSpec["inputs"]> = {};
  for (const [ph, info] of tpl.valueInputs) {
    const e = b.values.get(ph);
    if (!e) continue;
    let child = translateExpr(e, ctx);
    if (!compatible(child.check, info.check)) {
      ok = false;
      child = rawExpr(e, ctx);
    }
    const wrapper = b.bare.get(ph);
    if (wrapper && !keepsBare(wrapper, child)) exact = false;
    inputs[info.input] = valueInput(child);
  }
  for (const name of tpl.stmtInputs) {
    const body = b.stmts.get(name);
    if (!body) continue;
    const c = translateBody(body, ctx);
    if (c) inputs[name] = { block: c };
    if (LOOP_TYPES.has(tpl.type)) ctx.loopFixes.push({ spec, input: name, hasUpdate: hasScreenUpdate(body) });
  }
  if (Object.keys(inputs).length) spec.inputs = inputs;
  return { spec, ok, exact };
}

function rawCount(spec: BlockSpec): number {
  let n = 0;
  for (const b of walkSpecs(spec)) if (b.type === "raw_python" || b.type === "raw_python_expr") n++;
  return n;
}

function less(a: number[], b: number[]): boolean {
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return a[i] < b[i];
  return false;
}

/** Whether the generator leaves `child` unwrapped where it may add `wrapper(...)`. */
function keepsBare(wrapper: string, child: Built): boolean {
  if (wrapper === "str") return !!child.check && child.check.length > 0 && child.check.every((c) => c === "String");
  const num = child.spec.type === "math_number" ? Number(child.spec.fields?.NUM) : NaN;
  return wrapper === "int" ? Number.isInteger(num) : !Number.isNaN(num);
}
