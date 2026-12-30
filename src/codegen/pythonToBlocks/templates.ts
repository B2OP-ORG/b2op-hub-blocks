// Code templates derived from the block generators themselves: every block
// type is generated once per dropdown combination with placeholder blocks in
// its inputs and sentinel values in its free-form fields. The parsed result
// is a pattern the translator matches Python against (structurally, so
// parentheses and spacing don't matter). New blocks become translatable
// without writing a matcher.

import * as Blockly from "blockly/core";
import { Order, pythonGenerator } from "blockly/python";
import { registerAllBlocks } from "../../blocks";
import { resetLvglGen } from "../../blocks/generators/lvgl";
import { resetRemoteGen } from "../../blocks/generators/remote";
import { remoteSymbols } from "../../remote/registry";
import { buildToolbox } from "../../blocks/toolbox";
import { SCENE_BLOCKS } from "../../blocks/defs/scene";
import { REMOTE_BLOCKS } from "../../blocks/defs/remote";
import { NEOPIXEL_BLOCKS } from "../../blocks/defs/neopixel";
import { sceneList } from "../../scene/registry";
import { type Expr, type Stmt, dump } from "./ast";

export { dump };
import { parseExpression, parsePython } from "./parser";
import { postProcess } from "../pythonGen";

export const VALUE_PH = "__tplv_";
export const STMT_PH = "__tpls_";
export const FIELD_PH = "__tplf_";
export const VAR_PH = "__tplvar_";
const PH_END = "__";
/** Number-field sentinels: NUM_SENTINEL + field index. */
export const NUM_SENTINEL = 7310000;
/** Literal-input sentinels: LIT_SENTINEL + 1000 × input index (generators may fold an offset in). */
export const LIT_SENTINEL = 7320000;
/** Largest offset a generator folds into a literal input (e.g. 1-based → 0-based index). */
export const LIT_MAX_OFFSET = 50;

/** Blocks the translator builds by hand (literals, control flow, hats, procedures, carriers). */
const HAND_BUILT = new Set([
  "math_number", "text", "logic_boolean", "logic_null", "variables_get", "variables_set", "math_change",
  "lists_create_with", "controls_if", "controls_ifelse", "controls_repeat", "controls_repeat_ext", "controls_for",
  "controls_forEach", "controls_whileUntil", "controls_flow_statements",
  "procedures_defnoreturn", "procedures_defreturn", "procedures_callnoreturn", "procedures_callreturn", "procedures_ifreturn",
  "raw_python", "raw_python_expr", "python_import", "lvgl_hex_color", "lvgl_no_screen_update",
  "when_program_starts", "program_forever", "on_button_pressed", "scene_on_event", "net_on_message",
  "variables_get_dynamic", "variables_set_dynamic",
  "tpl_value", "tpl_stmt",
]);

/** Mutator variants tried for blocks whose shape depends on extra state. */
const EXTRA_STATES: Record<string, unknown[]> = {
  // 3+ items generate a comprehension: not invertible.
  text_join: [{ itemCount: 2 }],
};

const MAX_COMBOS = 256;

/**
 * Enumerated value of a dropdown marked `templateEmptyOrText` (any value, ""
 * for none, e.g. the message blocks' target hub): this variant captures the
 * field as free text, the "" variant matches code without it.
 */
const TEXT_CAPTURE = "\u0001text";

export interface Template {
  id: number;
  type: string;
  fields: Record<string, unknown>;
  extraState?: unknown;
  /** Exactly one of expr / stmts. */
  expr?: Expr;
  stmts?: Stmt[];
  /** Placeholder suffix → input name and check. */
  valueInputs: Map<string, { input: string; check: string[] | null }>;
  stmtInputs: Set<string>;
  /** Sentinel field name → kind. */
  fieldCaptures: Map<string, "text" | "number" | "variable">;
  /** Variable field name → the variable type it takes (typed fields only). */
  varTypes: Map<string, string>;
  /** Number-field sentinel value → field name. */
  numSentinels: Map<number, string>;
  /** Literal-input sentinel base → input name (variants for generators that fold number literals). */
  litInputs: Map<number, string>;
  outputCheck: string[] | null;
  /** Names the template assigns (generated widget names, …): match any name. */
  locals: Set<string>;
  /** Template source (for Opaque comparisons). */
  source: string;
  /** The block is in the toolbox (preferred over other blocks writing the same code). */
  inToolbox: boolean;
}

export interface TemplateSet {
  templates: Template[];
  index: Map<string, Template[]>;
  /** Canonical dumps of every statement the generators put in the preamble. */
  knownDefs: Set<string>;
  /** Statement blocks without a next connection (nothing can follow them). */
  noNext: Set<string>;
}

// ---------------------------------------------------------------------------
// Placeholder blocks
// ---------------------------------------------------------------------------

let placeholdersRegistered = false;

function registerPlaceholders(): void {
  if (placeholdersRegistered) return;
  placeholdersRegistered = true;
  Blockly.Blocks["tpl_value"] = {
    init(this: Blockly.Block) {
      this.setOutput(true, null);
    },
  };
  Blockly.Blocks["tpl_stmt"] = {
    init(this: Blockly.Block) {
      this.setPreviousStatement(true, null);
      this.setNextStatement(true, null);
    },
  };
  pythonGenerator.forBlock["tpl_value"] = (b: Blockly.Block) => [`${VALUE_PH}${b.data}${PH_END}`, Order.ATOMIC];
  pythonGenerator.forBlock["tpl_stmt"] = (b: Blockly.Block) => `${STMT_PH}${b.data}${PH_END}\n`;
}

// ---------------------------------------------------------------------------
// Index signatures
// ---------------------------------------------------------------------------

function isSentinelName(id: string): boolean {
  return id.startsWith(FIELD_PH) || id.startsWith(VAR_PH) || id.startsWith(VALUE_PH);
}

export function exprSig(e: Expr): string {
  switch (e.kind) {
    case "Name": return `Name:${isSentinelName(e.id) ? "*" : e.id}`;
    case "Attribute": return `Attr:${e.attr.startsWith(FIELD_PH) ? "*" : e.attr}`;
    case "Call": {
      const f = e.func;
      const name = f.kind === "Name" ? f.id : f.kind === "Attribute" ? f.attr : "*";
      return `Call:${isSentinelName(name) ? "*" : name}`;
    }
    case "BinOp": case "UnaryOp": case "BoolOp": return `${e.kind}:${e.op}`;
    case "Compare": return `Compare:${e.ops.join(",")}`;
    default: return `${e.kind}:*`;
  }
}

export function stmtSig(s: Stmt): string {
  switch (s.kind) {
    case "Expr": return `Expr/${exprSig(s.value)}`;
    case "Assign": return `Assign/${exprSig(s.value)}`;
    case "AugAssign": return `AugAssign/${s.op}`;
    default: return s.kind;
  }
}

/** Index keys to look a source node up under (exact, then wildcard). */
export function lookupKeys(sig: string): string[] {
  const i = sig.lastIndexOf(":");
  if (i < 0) return [sig];
  const wild = sig.slice(0, i + 1) + "*";
  return wild === sig ? [sig] : [sig, wild];
}

// ---------------------------------------------------------------------------
// Building
// ---------------------------------------------------------------------------

interface FieldPlan {
  enumerated: { name: string; values: unknown[] }[];
  text: string[];
  number: string[];
  variable: string[];
}

function planFields(block: Blockly.Block): FieldPlan {
  const plan: FieldPlan = { enumerated: [], text: [], number: [], variable: [] };
  for (const input of block.inputList) {
    for (const field of input.fieldRow) {
      const name = field.name;
      if (!name || !field.isSerializable()) continue;
      // FieldVariable is a FieldDropdown: test it first.
      if (field instanceof Blockly.FieldVariable) {
        plan.variable.push(name);
      } else if ((field as { templateEmptyOrText?: boolean }).templateEmptyOrText) {
        plan.enumerated.push({ name, values: ["", TEXT_CAPTURE] });
      } else if (field instanceof Blockly.FieldDropdown) {
        let opts: Blockly.MenuOption[] = [];
        try { opts = field.getOptions(false); } catch { opts = []; }
        const values = opts.map((o) => o[1]).filter((v) => v !== "");
        if (values.length) plan.enumerated.push({ name, values });
      } else if (field instanceof Blockly.FieldCheckbox) {
        plan.enumerated.push({ name, values: ["TRUE", "FALSE"] });
      } else if (field instanceof Blockly.FieldNumber) {
        plan.number.push(name);
      } else if (field instanceof Blockly.FieldTextInput) {
        plan.text.push(name);
      }
    }
  }
  return plan;
}

function combos(enumerated: FieldPlan["enumerated"]): Record<string, unknown>[] {
  let out: Record<string, unknown>[] = [{}];
  for (const { name, values } of enumerated) {
    const next: Record<string, unknown>[] = [];
    for (const c of out) {
      for (const v of values) {
        next.push({ ...c, [name]: v });
        if (next.length >= MAX_COMBOS) break;
      }
      if (next.length >= MAX_COMBOS) break;
    }
    out = next;
  }
  return out;
}

type Defs = { definitions_: Record<string, string> };

/** Generate one variant; null when it can't serve as a template. */
function buildVariant(
  ws: Blockly.Workspace,
  type: string,
  fields: Record<string, unknown>,
  extraState: unknown,
  id: number,
  knownDefs: Set<string>,
  literal: boolean,
): Template | null {
  ws.clear();
  let block: Blockly.Block;
  try {
    const state: Blockly.serialization.blocks.State = { type };
    if (Object.keys(fields).length) state.fields = fields as Record<string, unknown> as never;
    if (extraState !== undefined) state.extraState = extraState as never;
    block = Blockly.serialization.blocks.append(state, ws, { recordUndo: false });
  } catch {
    return null;
  }
  // The dropdowns may have reshaped the block (mutators): plan the rest now.
  for (const [name, v] of Object.entries(fields)) {
    if (block.getFieldValue(name) !== v) return null;
  }
  const plan = planFields(block);
  const fieldCaptures = new Map<string, "text" | "number" | "variable">();
  const numSentinels = new Map<number, string>();
  for (const [name, v] of Object.entries(fields)) {
    if (v !== TEXT_CAPTURE) continue;
    const sentinel = `${FIELD_PH}${name}${PH_END}`;
    block.getField(name)!.setValue(sentinel);
    fieldCaptures.set(name, "text");
  }
  plan.text.forEach((name) => {
    const f = block.getField(name)!;
    const sentinel = `${FIELD_PH}${name}${PH_END}`;
    f.setValue(sentinel);
    if (f.getValue() === sentinel) fieldCaptures.set(name, "text");
  });
  plan.number.forEach((name, i) => {
    const f = block.getField(name)!;
    f.setValue(NUM_SENTINEL + i);
    if (Number(f.getValue()) === NUM_SENTINEL + i) {
      fieldCaptures.set(name, "number");
      numSentinels.set(NUM_SENTINEL + i, name);
    }
  });
  const varTypes = new Map<string, string>();
  plan.variable.forEach((name) => {
    // Typed fields (NeoPixel strips) only accept a variable of their type.
    const type = (block.getField(name) as Blockly.FieldVariable).variableTypes?.[0] ?? "";
    if (type) varTypes.set(name, type);
    const v = ws.getVariableMap().createVariable(`${VAR_PH}${name}${PH_END}`, type);
    block.getField(name)!.setValue(v.getId());
    fieldCaptures.set(name, "variable");
  });

  // Mutator state after the dropdowns took effect (e.g. a list block turned into a statement).
  const saved = Blockly.serialization.blocks.save(block, { addInputBlocks: false, addNextBlocks: false });
  if (saved?.extraState !== undefined) extraState = saved.extraState;

  const valueInputs = new Map<string, { input: string; check: string[] | null }>();
  const stmtInputs = new Set<string>();
  const litInputs = new Map<number, string>();
  for (const input of block.inputList) {
    const conn = input.connection;
    if (!conn || !input.name) continue;
    if (input.type === Blockly.inputs.inputTypes.VALUE) {
      const check = conn.getCheck();
      valueInputs.set(input.name, { input: input.name, check });
      if (literal && (!check || check.includes("Number"))) {
        const base = LIT_SENTINEL + 1000 * litInputs.size;
        const num = ws.newBlock("math_number");
        num.setFieldValue(base, "NUM");
        conn.connect(num.outputConnection!);
        litInputs.set(base, input.name);
        continue;
      }
      const ph = ws.newBlock("tpl_value");
      ph.data = input.name;
      conn.connect(ph.outputConnection!);
    } else if (input.type === Blockly.inputs.inputTypes.STATEMENT) {
      const ph = ws.newBlock("tpl_stmt");
      ph.data = input.name;
      conn.connect(ph.previousConnection!);
      stmtInputs.add(input.name);
    }
  }

  const gen = pythonGenerator;
  let code: string;
  let code2 = "";
  try {
    gen.init(ws);
    resetRemoteGen();
    resetLvglGen();
    const out = gen.blockToCode(block);
    code = postProcess(Array.isArray(out) ? out[0] : out);
    if (!block.outputConnection) {
      // A second copy in the same pass: names that differ are generated
      // per block (widget variables) and may be anything in the source.
      const copy = Blockly.serialization.blocks.append(Blockly.serialization.blocks.save(block)!, ws, { recordUndo: false });
      const out2 = gen.blockToCode(copy);
      code2 = Array.isArray(out2) ? out2[0] : out2;
    }
  } catch {
    return null;
  }
  const defs = { ...(gen as unknown as Defs).definitions_ };
  (gen as unknown as Defs).definitions_ = {};
  delete defs["variables"];
  for (const d of Object.values(defs)) {
    const dd = postProcess(d);
    for (const s of parsePython(dd).body) if (s.kind !== "Comment") knownDefs.add(dump(s, dd));
  }
  if (!code || !code.trim()) return null;
  if (literal) {
    // Only worth a template when the generator changed a literal (folded an offset in).
    const nums = (code.match(/\d+/g) ?? []).map(Number);
    const folded = nums.some((n) => [...litInputs.keys()].some((b) => n !== b && Math.abs(n - b) <= LIT_MAX_OFFSET));
    if (!folded) return null;
  }

  const outputCheck = block.outputConnection ? block.outputConnection.getCheck() : null;
  const base = { id, type, fields, extraState, valueInputs, stmtInputs, fieldCaptures, varTypes, numSentinels, litInputs, outputCheck, source: code, inToolbox: toolboxTypes().has(type) };
  if (block.outputConnection) {
    const expr = parseExpression(code);
    if (!expr || isTrivialExpr(expr)) return null;
    return { ...base, expr, locals: new Set() };
  }
  const stmts = parsePython(code).body.filter((s) => s.kind !== "Comment");
  if (!stmts.length || stmts.some((s) => s.kind === "Raw" || s.kind === "Pass")) return null;
  const locals = new Set<string>();
  const stmts2 = parsePython(code2).body.filter((s) => s.kind !== "Comment");
  stmts.forEach((s, i) => {
    const s2 = stmts2[i];
    if (s.kind !== "Assign" || s2?.kind !== "Assign") return;
    s.targets.forEach((t, j) => {
      const t2 = s2.targets[j];
      if (t.kind === "Name" && t2?.kind === "Name" && t.id !== t2.id) locals.add(t.id);
    });
  });
  return { ...base, stmts, locals };
}

/** A pattern with nothing to anchor on (e.g. `0` for a deleted remote control). */
function isTrivialExpr(e: Expr): boolean {
  return e.kind === "Num" || e.kind === "Str" || e.kind === "Const" || (e.kind === "Name" && e.id.startsWith(VALUE_PH));
}

let toolboxCache: Set<string> | null = null;

function toolboxTypes(): Set<string> {
  if (toolboxCache) return toolboxCache;
  const out = new Set<string>();
  const visit = (n: unknown) => {
    if (Array.isArray(n)) n.forEach(visit);
    else if (n && typeof n === "object") {
      const o = n as Record<string, unknown>;
      if (o.kind === "block" && typeof o.type === "string") out.add(o.type);
      if (o.contents) visit(o.contents);
    }
  };
  visit(buildToolbox(true));
  for (const d of [...SCENE_BLOCKS, ...REMOTE_BLOCKS, ...NEOPIXEL_BLOCKS]) out.add(d.type);
  return (toolboxCache = out);
}

function blockTypes(): string[] {
  return Object.keys(pythonGenerator.forBlock).filter((t) => !HAND_BUILT.has(t) && Blockly.Blocks[t]);
}

function buildTemplates(): TemplateSet {
  registerAllBlocks();
  registerPlaceholders();
  const ws = new Blockly.Workspace();
  const templates: Template[] = [];
  const knownDefs = new Set<string>();
  const noNext = new Set<string>();
  const seen = new Set<string>();
  const wasEvents = Blockly.Events.isEnabled();
  Blockly.Events.disable();
  try {
    for (const type of blockTypes()) {
      let plan: FieldPlan;
      try {
        ws.clear();
        const probe = ws.newBlock(type);
        plan = planFields(probe);
        if (probe.previousConnection && !probe.nextConnection) noNext.add(type);
      } catch {
        continue;
      }
      for (const extraState of EXTRA_STATES[type] ?? [undefined]) {
        for (const fields of combos(plan.enumerated)) {
          for (const literal of [false, true]) {
            const t = buildVariant(ws, type, fields, extraState, templates.length, knownDefs, literal);
            if (!t) continue;
            // First block wins identical patterns (e.g. the same call reached two ways).
            const key = t.expr ? `e${dump(t.expr, t.source)}` : `s${dump(t.stmts, t.source)}`;
            if (seen.has(key)) continue;
            seen.add(key);
            templates.push(t);
          }
        }
      }
    }
  } finally {
    ws.dispose();
    if (wasEvents) Blockly.Events.enable();
  }
  const index = new Map<string, Template[]>();
  for (const t of templates) {
    const key = t.expr ? `E|${exprSig(t.expr)}` : `S|${stmtSig(t.stmts![0])}`;
    const list = index.get(key) ?? [];
    list.push(t);
    index.set(key, list);
  }
  return { templates, index, knownDefs, noNext };
}

let cache: { key: string; set: TemplateSet } | null = null;

/** Templates for the current project (scenes and remote names shape some of them). */
export function getTemplates(): TemplateSet {
  const key = JSON.stringify([sceneList(), remoteSymbols()]);
  if (!cache || cache.key !== key) cache = { key, set: buildTemplates() };
  return cache.set;
}
