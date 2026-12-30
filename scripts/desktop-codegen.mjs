// Golden files for the desktop app's Python generator (desktop/src/blocks/codegen): workspaces
// and the Python the web app generates for them (src/codegen/pythonGen.ts). The C++ generator
// must write the same bytes. Used by export-desktop.mjs.
//
// Files below desktop/tests/data/golden/codegen/:
//   blocks.json   every block type alone with default values, once per dropdown option; every
//                 input empty / with its shadow / with real blocks; operator precedence pairs
//   random.json   random valid programs from a fixed seed
//   tests.json    every workspace the web app's codegen tests generate Python for (recorded by
//                 running them, see desktop-codegen-record.ts)
//   toBlocks.json        Python → blocks (src/codegen/pythonToBlocks): the Python of every case
//                        above and the examples, with the workspace the web app makes of it, whether
//                        raw blocks remain, the Python of that workspace and whether it is the same
//                        program (src/codegen/translate.ts)
//   toBlocksTests.json   the same for the sources the web app's Python → blocks tests translate
//
// Each case: { name, workspace (Blockly's saved JSON as text), python }. The scenes and remote
// names the generator saw, and the scene modules its name database reserves (Blockly creates
// that database once, with the reserved words of the first run), are in "context" (shared by
// the cases of a file) or in the case itself.

import { promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";
import { createServer } from "vite";
import { blocklyNodePlugin, registerAgain, withFixedRandom } from "./desktop-blocks.mjs";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const require = createRequire(path.join(REPO_ROOT, "package.json"));

// The web modules wrap Blockly's Python generator when they register their blocks (loops,
// text inputs, variables). Blockly is one instance per process but every vite server registers
// anew, so the generator is put back the way Blockly made it before each registration here.
const python = require("blockly/python");
const PRISTINE = { forBlock: { ...python.pythonGenerator.forBlock }, reserved: python.pythonGenerator.RESERVED_WORDS_ };

function restoreGenerator() {
  const gen = python.pythonGenerator;
  for (const key of Object.keys(gen.forBlock)) delete gen.forBlock[key];
  Object.assign(gen.forBlock, PRISTINE.forBlock);
  delete gen.valueToCode; // wrapValueToCode() sets an own property
  gen.RESERVED_WORDS_ = PRISTINE.reserved;
  gen.nameDB_ = undefined;
}

/** Scenes and remote names every generated case sees. */
const CONTEXT_SCENES = (kinds) => [
  { module: "menu", widgets: kinds.map((kind) => ({ name: `${kind}0`, kind })) },
  { module: "screens.info", widgets: [{ name: "title", kind: "label" }, { name: "ok", kind: "button" }, { name: "pick", kind: "list" }] },
];
const CONTEXT_REMOTES = [
  { name: "speed", id: 0, type: 0, role: "control", kind: "slider" },
  { name: "ratio", id: 1, type: 1, role: "control", kind: "slider" },
  { name: "go", id: 2, type: 2, role: "control", kind: "switch" },
  { name: "word", id: 3, type: 3, role: "control", kind: "text_input" },
  { name: "stick_x", id: 4, type: 0, role: "control", kind: "joystick" },
  { name: "items", id: 6, type: 0, role: "control", kind: "slider" },
  { name: "temp", id: 10, type: 1, role: "indicator", kind: "display" },
  { name: "count", id: 11, type: 0, role: "indicator", kind: "gauge" },
  { name: "lamp", id: 12, type: 2, role: "indicator", kind: "led" },
  { name: "status", id: 13, type: 3, role: "indicator", kind: "display" },
];

const collections = new WeakMap();

/** Exporters for desktop/data/generated/ (see export-desktop.mjs). */
export const codegenExporters = [
  {
    // What Python → blocks needs besides the block definitions: the order the web app's
    // generators were registered in (templates are tried in that order) and the widget kinds
    // each kind of scene field lists. And the RGB values of the lpf2.color names for the screen.
    file: "blocks/generators.json",
    data: async () => withOwnServer(async (load) => {
      const Blockly = require("blockly/core");
      restoreGenerator();
      const blocks = await load("/src/blocks/index.ts");
      registerAgain(Blockly, () => blocks.registerAllBlocks());
      const { SCENE_FIELD_KINDS, SCENE_BLOCKS } = await load("/src/blocks/defs/scene.ts");
      const { REMOTE_BLOCKS } = await load("/src/blocks/defs/remote.ts");
      const { NEOPIXEL_BLOCKS } = await load("/src/blocks/defs/neopixel.ts");
      const { LPF2_TO_RGB } = await load("/src/blocks/generators/lvgl.ts");
      const { buildToolbox } = await load("/src/blocks/toolbox.ts");
      // As toolboxTypes() in src/codegen/pythonToBlocks/templates.ts.
      const toolbox = new Set();
      const visit = (n) => {
        if (Array.isArray(n)) n.forEach(visit);
        else if (n && typeof n === "object") {
          if (n.kind === "block" && typeof n.type === "string") toolbox.add(n.type);
          if (n.contents) visit(n.contents);
        }
      };
      visit(buildToolbox(true));
      for (const d of [...SCENE_BLOCKS, ...REMOTE_BLOCKS, ...NEOPIXEL_BLOCKS]) toolbox.add(d.type);
      return { order: Object.keys(python.pythonGenerator.forBlock), sceneFieldKinds: SCENE_FIELD_KINDS, toolboxTypes: [...toolbox].sort(), colors: LPF2_TO_RGB };
    }),
  },
];

/** Exporters for desktop/tests/data/golden/ (see export-desktop.mjs). */
export const codegenGoldenExporters = [
  { file: "codegen/blocks.json", data: async (load) => (await collect(load)).blocks },
  { file: "codegen/random.json", data: async (load) => (await collect(load)).random },
  { file: "codegen/tests.json", data: async () => recordTests() },
  { file: "codegen/toBlocks.json", data: async (load) => collectToBlocks(load) },
  { file: "codegen/toBlocksTests.json", data: async () => recordToBlocksTests() },
];

function collect(load) {
  if (!collections.has(load)) collections.set(load, withOwnServer(collectCodegen));
  return collections.get(load);
}

/** Runs `fn` with a loader of its own: fresh web modules that register the blocks once. */
async function withOwnServer(fn) {
  const server = await createServer({
    root: REPO_ROOT,
    configFile: path.join(REPO_ROOT, "vite.config.ts"),
    logLevel: "error",
    appType: "custom",
    server: { middlewareMode: true, hmr: false, ws: false, watch: null },
    optimizeDeps: { noDiscovery: true, include: [] },
    plugins: [blocklyNodePlugin()],
    ssr: { noExternal: ["blockly"] },
  });
  try {
    return await fn((module) => server.ssrLoadModule(module));
  } finally {
    await server.close();
  }
}

async function collectCodegen(load) {
  return withFixedRandom(async () => {
    const Blockly = require("blockly/core");
    const i18next = (await import("i18next")).default;
    await load("/src/i18n/index.ts");
    await i18next.changeLanguage("en");
    restoreGenerator();
    const blocks = await load("/src/blocks/index.ts");
    registerAgain(Blockly, () => blocks.registerAllBlocks());
    const { workspaceToPython } = await load("/src/codegen/pythonGen.ts");
    const { fillAllShadows } = await load("/src/blocks/autoShadow.ts");
    const { setScenes } = await load("/src/scene/registry.ts");
    const { setRemoteSymbols } = await load("/src/remote/registry.ts");
    const { SCENE_KINDS } = await sceneKinds(load);

    const scenes = CONTEXT_SCENES(SCENE_KINDS);
    setScenes(scenes.map((s) => ({ ...s, fileId: `${s.module}.py`, path: `${s.module.replace(".", "/")}.py` })));
    setRemoteSymbols(CONTEXT_REMOTES.map((r) => ({ ...r, file: "controller.remote", uid: r.name })));
    const context = { scenes, remotes: CONTEXT_REMOTES.map(({ name, id, type, role }) => ({ name, id, type, role })) };

    const { DEVICE_VAR_NAMES } = await load("/src/blocks/setup.ts");
    const { NET_HANDLER_PARAMS } = await load("/src/blocks/defs/net.ts");
    const base = new Set([...PRISTINE.reserved.split(","), ...DEVICE_VAR_NAMES, ...NET_HANDLER_PARAMS]);
    const ctx = { Blockly, workspaceToPython, fillAllShadows, skipped: [] };
    const types = Object.keys(Blockly.Blocks).filter((t) => !MUTATOR_ONLY.has(t)).sort();
    const cases = [
      ...typeCases(ctx, types),
      ...inputCases(ctx, types),
      ...precedenceCases(ctx),
      ...nameCases(ctx),
    ];
    const random = randomCases(ctx, types);
    // The name database keeps the reserved words of its first run (scene modules then).
    context.reserved = [...python.pythonGenerator.nameDB_.reservedWords].filter((w) => !base.has(w)).sort();
    if (ctx.skipped.length) console.warn(`codegen goldens: skipped ${ctx.skipped.length} cases the web app can't generate:\n  ${ctx.skipped.join("\n  ")}`);
    return { blocks: { context, cases }, random: { context, cases: random } };
  });
}

async function sceneKinds(load) {
  const model = await load("/src/scene/model.ts");
  return { SCENE_KINDS: Object.keys(model.KIND_LABEL) };
}

/** Mini blocks of Blockly's mutator dialogs: they never occur in a saved workspace. */
const MUTATOR_ONLY = new Set([
  "controls_if_if", "controls_if_elseif", "controls_if_else", "lists_create_with_container", "lists_create_with_item",
  "text_create_join_container", "text_create_join_item", "procedures_mutatorcontainer", "procedures_mutatorarg",
]);

const VARIABLES = [
  { name: "x", id: "v-x" }, { name: "y", id: "v-y" }, { name: "out", id: "v-out" }, { name: "item", id: "v-item" },
  { name: "strip", id: "v-strip", type: "NeoPixel" },
];
const PROC_DEF = { type: "procedures_defreturn", fields: { NAME: "do_it" }, extraState: { params: [{ name: "a", id: "v-a", argId: "arg-a" }, { name: "b", id: "v-b", argId: "arg-b" }] } };
const PROC_DEF_VOID = { type: "procedures_defnoreturn", fields: { NAME: "run_it" }, extraState: { params: [{ name: "a", id: "v-a", argId: "arg-a2" }] } };

/** A new workspace with the shared variables (and the procedures calls refer to). */
function newWorkspace(Blockly, withProcedures) {
  const ws = new Blockly.Workspace();
  for (const v of VARIABLES) ws.createVariable(v.name, v.type ?? "", v.id);
  if (withProcedures) {
    const def = Blockly.serialization.blocks.append(PROC_DEF, ws);
    def.moveBy(1000, 0);
    const def2 = Blockly.serialization.blocks.append(PROC_DEF_VOID, ws);
    def2.moveBy(1000, 200);
  }
  return ws;
}

/** `state` as a block of `ws`, with default shadows in its empty inputs. */
function appendFilled({ Blockly, fillAllShadows }, ws, state) {
  const block = Blockly.serialization.blocks.append(state, ws);
  fillAllShadows(ws);
  return block;
}

/** Places `block` in a program: values in `out = …`, statements under their own hat. */
function place(Blockly, ws, block, row) {
  const y = row * 120;
  if (block.outputConnection) {
    const hat = ws.newBlock("when_program_starts");
    hat.moveBy(0, y);
    const set = Blockly.serialization.blocks.append({ type: "variables_set", fields: { VAR: { id: "v-out" } } }, ws);
    set.getInput("VALUE").connection.connect(block.outputConnection);
    hat.getInput("DO").connection.connect(set.previousConnection);
  } else if (block.previousConnection) {
    const hat = ws.newBlock("when_program_starts");
    hat.moveBy(0, y);
    hat.getInput("DO").connection.connect(block.previousConnection);
  } else {
    block.moveBy(0, y);
    // Hats run their body: give empty ones something to do.
    for (const input of block.inputList) {
      if (input.type !== Blockly.inputs.inputTypes.STATEMENT || input.connection.targetBlock()) continue;
      const body = Blockly.serialization.blocks.append({ type: "text_print", inputs: { TEXT: { shadow: { type: "text", fields: { TEXT: "body" } } } } }, ws);
      input.connection.connect(body.previousConnection);
    }
  }
}

/** One golden case from a workspace; null (and noted) when the web app can't generate it. */
function finish(ctx, name, ws) {
  const { Blockly, workspaceToPython } = ctx;
  // The Python of the saved workspace as the web app opens it: built here block by block, the
  // order of children (and with it of variables) would follow the order they were attached.
  const state = Blockly.serialization.workspaces.save(ws);
  ws.dispose();
  const loaded = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load(state, loaded);
    const python = workspaceToPython(loaded);
    // As text: indented JSON of every workspace would make the file several times larger.
    return { name, workspace: JSON.stringify(Blockly.serialization.workspaces.save(loaded)), python };
  } catch (e) {
    ctx.skipped.push(`${name}: ${e.message}`);
    return null;
  } finally {
    loaded.dispose();
  }
}

/** Values of a dropdown field, as getOptions() lists them (no separators). */
function dropdownValues(Blockly, field) {
  if (!(field instanceof Blockly.FieldDropdown)) return [];
  try {
    return field.getOptions(false).filter((o) => Array.isArray(o)).map((o) => o[1])
      .filter((value) => value !== "RENAME_VARIABLE_ID" && value !== "DELETE_VARIABLE_ID");
  } catch {
    return [];
  }
}

function fieldsOf(block) {
  return block.inputList.flatMap((input) => input.fieldRow).filter((f) => f.name && f.EDITABLE);
}

const usesProcedures = (type) => type.startsWith("procedures_call");

/** Default state of a type: the call blocks call the procedures of newWorkspace(). */
function baseState(type) {
  if (type === "procedures_callreturn") return { type, extraState: { name: "do_it", params: ["a", "b"] } };
  if (type === "procedures_callnoreturn") return { type, extraState: { name: "run_it", params: ["a"] } };
  return { type };
}

// ── 1. Every type alone, once per dropdown option ────────────────────────────────────────────

function typeCases(ctx, types) {
  const { Blockly } = ctx;
  const out = [];
  for (const type of types) {
    const ws = newWorkspace(Blockly, usesProcedures(type) || type.startsWith("procedures_"));
    let row = 0;
    const probe = appendFilled(ctx, ws, baseState(type));
    const base = Blockly.serialization.blocks.save(probe);
    place(Blockly, ws, probe, row++);
    for (const field of fieldsOf(probe)) {
      for (const value of dropdownValues(Blockly, field)) {
        if (value === field.getValue()) continue;
        const block = appendFilled(ctx, ws, base);
        block.setFieldValue(value, field.name);
        ctx.fillAllShadows(ws);
        place(Blockly, ws, block, row++);
      }
    }
    const c = finish(ctx, `type ${type}`, ws);
    if (c) out.push(c);
  }
  return out;
}

// ── 2. Every input empty, with its shadow, with real blocks ──────────────────────────────────

/** Real blocks for value inputs: no output check, a text, an operator, a call. */
const REAL_VALUES = [
  { name: "variable", state: { type: "variables_get", fields: { VAR: { id: "v-x" } } } },
  { name: "text", state: { type: "text", fields: { TEXT: "it's" } } },
  { name: "sum", state: { type: "math_arithmetic", fields: { OP: "ADD" }, inputs: { A: { block: { type: "variables_get", fields: { VAR: { id: "v-x" } } } }, B: { shadow: { type: "math_number", fields: { NUM: 1 } } } } } },
  { name: "negative", state: { type: "math_number", fields: { NUM: -2 } } },
  { name: "list", state: { type: "lists_create_with", extraState: { itemCount: 2 }, inputs: { ADD0: { block: { type: "math_number", fields: { NUM: 1 } } }, ADD1: { block: { type: "math_number", fields: { NUM: 2 } } } } } },
  { name: "boolean", state: { type: "logic_compare", fields: { OP: "LT" }, inputs: { A: { block: { type: "variables_get", fields: { VAR: { id: "v-x" } } } }, B: { block: { type: "math_number", fields: { NUM: 3 } } } } } },
];

function inputCases(ctx, types) {
  const { Blockly } = ctx;
  const out = [];
  for (const type of types) {
    const ws = newWorkspace(Blockly, usesProcedures(type) || type.startsWith("procedures_"));
    const probe = appendFilled(ctx, ws, baseState(type));
    const base = Blockly.serialization.blocks.save(probe);
    const inputs = probe.inputList.filter((i) => i.connection).map((i) => ({ name: i.name, type: i.type }));
    probe.dispose();
    if (!inputs.length) {
      ws.dispose();
      continue;
    }
    let row = 0;
    for (const input of inputs) {
      if (input.type === Blockly.inputs.inputTypes.STATEMENT) {
        const block = appendFilled(ctx, ws, base);
        const body = Blockly.serialization.blocks.append({ type: "hub_wait", inputs: { SECONDS: { shadow: { type: "math_number", fields: { NUM: 1 } } } },
          next: { block: { type: "variables_set", fields: { VAR: { id: "v-y" } }, inputs: { VALUE: { block: { type: "math_number", fields: { NUM: 2 } } } } } } }, ws);
        block.getInput(input.name).connection.connect(body.previousConnection);
        place(Blockly, ws, block, row++);
        continue;
      }
      // Empty: no block, no shadow.
      const empty = Blockly.serialization.blocks.append(base, ws);
      const conn = empty.getInput(input.name).connection;
      conn.setShadowState(null);
      conn.targetBlock()?.dispose();
      place(Blockly, ws, empty, row++);
      for (const real of REAL_VALUES) {
        const block = Blockly.serialization.blocks.append(base, ws);
        const value = Blockly.serialization.blocks.append(real.state, ws);
        const target = block.getInput(input.name).connection;
        if (!ws.connectionChecker.canConnect(target, value.outputConnection, false)) {
          block.dispose();
          value.dispose();
          continue;
        }
        target.connect(value.outputConnection);
        place(Blockly, ws, block, row++);
      }
    }
    const c = finish(ctx, `inputs ${type}`, ws);
    if (c) out.push(c);
  }
  return out;
}

// ── 3. Operator precedence ───────────────────────────────────────────────────────────────────

const v = (id = "v-x") => ({ block: { type: "variables_get", fields: { VAR: { id } } } });
const n = (num) => ({ block: { type: "math_number", fields: { NUM: num } } });
const raw = (code) => ({ type: "raw_python_expr", fields: { CODE: code } });

/** Expressions of every precedence the generators give (and the inputs they have). */
const EXPRESSIONS = [
  { type: "math_number", fields: { NUM: -5 } },
  { type: "math_number", fields: { NUM: 0.1 } },
  { type: "variables_get", fields: { VAR: { id: "v-x" } } },
  ...["ADD", "MINUS", "MULTIPLY", "DIVIDE", "POWER"].map((op) => ({ type: "math_arithmetic", fields: { OP: op }, inputs: { A: v(), B: n(2) } })),
  ...["NEG", "ROOT", "ABS"].map((op) => ({ type: "math_single", fields: { OP: op }, inputs: { NUM: v() } })),
  ...["SIN", "ASIN"].map((op) => ({ type: "math_trig", fields: { OP: op }, inputs: { NUM: v() } })),
  { type: "math_modulo", inputs: { DIVIDEND: v(), DIVISOR: n(3) } },
  ...["PI", "GOLDEN_RATIO", "INFINITY"].map((c) => ({ type: "math_constant", fields: { CONSTANT: c } })),
  ...["EVEN", "POSITIVE", "PRIME"].map((p) => ({ type: "math_number_property", fields: { PROPERTY: p }, inputs: { NUMBER_TO_CHECK: v() } })),
  { type: "math_atan2", inputs: { X: v(), Y: n(1) } },
  { type: "logic_compare", fields: { OP: "EQ" }, inputs: { A: v(), B: n(1) } },
  ...["AND", "OR"].map((op) => ({ type: "logic_operation", fields: { OP: op }, inputs: { A: v(), B: v("v-y") } })),
  { type: "logic_negate", inputs: { BOOL: v() } },
  { type: "logic_ternary", inputs: { IF: v(), THEN: n(1), ELSE: n(2) } },
  { type: "text_isEmpty", inputs: { VALUE: v() } },
  { type: "text_join", extraState: { itemCount: 2 }, inputs: { ADD0: v(), ADD1: { block: { type: "text", fields: { TEXT: "!" } } } } },
  { type: "text_length", inputs: { VALUE: v() } },
  { type: "lists_repeat", inputs: { ITEM: v(), NUM: n(3) } },
  { type: "lists_getIndex", fields: { MODE: "GET", WHERE: "FROM_START" }, inputs: { VALUE: v(), AT: n(2) } },
  { type: "color_literal", fields: { COLOR: "RED" } },
  { type: "hub_imu_axis", fields: { AXIS: "yaw" } },
  { type: "pin_read", inputs: { PIN: { block: { type: "pin_number", fields: { PIN: "4" } } } } },
  { type: "remote_get_number", fields: { NAME: "speed" } },
  { type: "remote_get_number", fields: { NAME: "items" } },
  raw("a + b"), raw("-3"), raw("f(x)"), raw("x if y else z"), raw("'a, b'"), raw("d[1]"),
];

function precedenceCases(ctx) {
  const { Blockly } = ctx;
  const out = [];
  for (const outer of EXPRESSIONS) {
    const probeSpace = newWorkspace(Blockly, false);
    const probe = Blockly.serialization.blocks.append(outer, probeSpace);
    const inputs = probe.inputList.filter((i) => i.type === Blockly.inputs.inputTypes.VALUE).map((i) => i.name);
    probeSpace.dispose();
    for (const name of inputs) {
      const ws = newWorkspace(Blockly, false);
      let row = 0;
      for (const inner of EXPRESSIONS) {
        const others = Object.fromEntries(Object.entries(outer.inputs ?? {}).filter(([key]) => key !== name));
        const block = Blockly.serialization.blocks.append({ ...outer, inputs: others }, ws);
        const value = Blockly.serialization.blocks.append(inner, ws);
        const target = block.getInput(name).connection;
        target.targetBlock()?.dispose();
        if (!ws.connectionChecker.canConnect(target, value.outputConnection, false)) {
          block.dispose();
          value.dispose();
          continue;
        }
        target.connect(value.outputConnection);
        ctx.fillAllShadows(ws);
        place(Blockly, ws, block, row++);
      }
      const c = finish(ctx, `precedence ${outer.type}${outer.fields ? " " + Object.values(outer.fields).map((f) => (typeof f === "object" ? f.id : f)).join(" ") : ""} ${name}`, ws);
      if (c) out.push(c);
    }
  }
  return out;
}

// ── Names: reserved words, clashes, non-Latin letters ────────────────────────────────────────

function nameCases(ctx) {
  const { Blockly } = ctx;
  const out = [];
  const names = ["print", "len", "motor_a", "hub", "lv", "count", "x_1", "1st", "a b", "A_b", "héllo", "日本", "", "math", "Number", "msg_value", "menu", "screens"];
  const ws = new Blockly.Workspace();
  names.forEach((name, i) => ws.createVariable(name || "unnamed", "", `v${i}`));
  let row = 0;
  for (let i = 0; i < names.length; i++) {
    const block = appendFilled(ctx, ws, { type: "variables_set", fields: { VAR: { id: `v${i}` } }, inputs: { VALUE: { block: { type: "math_number", fields: { NUM: i } } } } });
    place(Blockly, ws, block, row++);
  }
  // Loop helper names next to user variables called like them.
  for (const state of [
    { type: "controls_repeat_ext", inputs: { TIMES: n(3) } },
    { type: "controls_for", fields: { VAR: { id: "v5" } }, inputs: { FROM: v("v0"), TO: v("v1"), BY: n(2) } },
    { type: "text_join", extraState: { itemCount: 3 } },
    { type: "lvgl_label" }, { type: "lvgl_label" }, { type: "lvgl_rect" },
  ]) place(Blockly, ws, appendFilled(ctx, ws, state), row++);
  ws.createVariable("label0", "", "v-label0");
  ws.createVariable("count2", "", "v-count2");
  place(Blockly, ws, appendFilled(ctx, ws, { type: "variables_set", fields: { VAR: { id: "v-label0" } } }), row++);
  place(Blockly, ws, appendFilled(ctx, ws, { type: "variables_set", fields: { VAR: { id: "v-count2" } } }), row++);
  const def = Blockly.serialization.blocks.append({ type: "procedures_defnoreturn", fields: { NAME: "print" }, extraState: { params: [{ name: "len", id: "v1", argId: "p1" }] } }, ws);
  def.moveBy(800, 0);
  const c = finish(ctx, "names", ws);
  if (c) out.push(c);
  return out;
}

// ── 5. Random programs ───────────────────────────────────────────────────────────────────────

/** xorshift32 with its own state (Math.random is fixed for Blockly's ids). */
function rng(seed) {
  let s = seed >>> 0 || 1;
  const next = () => {
    s ^= s << 13; s >>>= 0;
    s ^= s >>> 17;
    s ^= s << 5; s >>>= 0;
    return s / 0x100000000;
  };
  return { next, int: (n) => Math.floor(next() * n), pick: (xs) => xs[Math.floor(next() * xs.length)], chance: (p) => next() < p };
}

const HATS = ["when_program_starts", "program_forever", "on_button_pressed", "net_on_message", "scene_on_event"];
const SHAPED = {
  controls_if: (r) => ({ elseIfCount: r.int(3), hasElse: r.chance(0.5) }),
  text_join: (r) => ({ itemCount: r.int(5) }),
  lists_create_with: (r) => ({ itemCount: r.int(4) }),
};

function randomCases(ctx, types) {
  const { Blockly } = ctx;
  const probeSpace = newWorkspace(Blockly, true);
  const kinds = {};
  for (const type of types) {
    if (HATS.includes(type) || type.startsWith("procedures_def")) continue;
    try {
      const b = Blockly.serialization.blocks.append(baseState(type), probeSpace);
      kinds[type] = b.outputConnection ? "value" : b.previousConnection ? "statement" : null;
      b.dispose();
    } catch {
      kinds[type] = null;
    }
  }
  probeSpace.dispose();
  const statements = Object.keys(kinds).filter((t) => kinds[t] === "statement");
  const values = Object.keys(kinds).filter((t) => kinds[t] === "value");

  const out = [];
  const r = rng(20261222);
  for (let program = 0; out.length < 40 && program < 200; program++) {
    const ws = newWorkspace(Blockly, true);
    const randomize = (block) => {
      for (const field of fieldsOf(block)) {
        const options = dropdownValues(Blockly, field);
        if (options.length && r.chance(0.6)) {
          try { block.setFieldValue(r.pick(options), field.name); } catch { /* refused */ }
        } else if (field instanceof Blockly.FieldNumber && r.chance(0.5)) {
          block.setFieldValue(r.pick([0, 1, -1, 2.5, 10, 0.125, 255, 1e21, -0.5]), field.name);
        } else if (field instanceof Blockly.FieldTextInput && !(field instanceof Blockly.FieldNumber) && r.chance(0.5)) {
          block.setFieldValue(r.pick(["hi", "it's", 'say "x"', "a\\b", "", "two words", "ünï"]), field.name);
        } else if (field instanceof Blockly.FieldVariable && r.chance(0.5)) {
          const choices = ws.getVariableMap().getVariablesOfType(field.getVariable()?.type ?? "").map((x) => x.getId());
          if (choices.length) block.setFieldValue(r.pick(choices), field.name);
        }
      }
    };
    const make = (type) => {
      const state = baseState(type);
      if (SHAPED[type]) state.extraState = SHAPED[type](r);
      const block = Blockly.serialization.blocks.append(state, ws);
      randomize(block);
      return block;
    };
    const fillValues = (block, depth) => {
      for (const input of block.inputList) {
        const conn = input.connection;
        if (!conn) continue;
        if (input.type === Blockly.inputs.inputTypes.STATEMENT) {
          if (depth < 3) chain(conn, depth + 1, depth === 0 ? 3 + r.int(6) : r.int(4));
          continue;
        }
        if (r.chance(0.15)) {
          conn.setShadowState(null);
          conn.targetBlock()?.dispose();
          continue;
        }
        if (depth >= 3 || r.chance(0.3)) continue; // keep the default shadow
        for (let tries = 0; tries < 6; tries++) {
          const child = make(r.pick(values));
          if (ws.connectionChecker.canConnect(conn, child.outputConnection, false)) {
            conn.connect(child.outputConnection);
            fillValues(child, depth + 1);
            break;
          }
          child.dispose();
        }
      }
      ctx.fillAllShadows(ws);
    };
    const chain = (conn, depth, count) => {
      let at = conn;
      for (let i = 0; i < count; i++) {
        const block = make(r.pick(statements));
        if (!at || !ws.connectionChecker.canConnect(at, block.previousConnection, false)) {
          block.dispose();
          continue;
        }
        at.connect(block.previousConnection);
        ctx.fillAllShadows(ws);
        fillValues(block, depth);
        at = block.nextConnection;
      }
    };
    const hats = 1 + r.int(3);
    for (let h = 0; h < hats; h++) {
      const type = h === 0 ? "when_program_starts" : r.pick([...HATS, "procedures_defnoreturn", "procedures_defreturn"]);
      const hat = type.startsWith("procedures_def")
        ? Blockly.serialization.blocks.append({ type, fields: { NAME: `f${h}` }, extraState: { params: [{ name: "a", id: "v-a", argId: `p${h}` }] } }, ws)
        : make(type);
      hat.moveBy(r.int(400), 150 * h + r.int(100));
      if (type === "net_on_message") hat.setFieldValue(r.pick(["go", "stop now", ""]), "NAME");
      fillValues(hat, 0);
    }
    if (r.chance(0.2)) {
      // A disabled block and a comment: both change the output.
      const all = ws.getAllBlocks(true).filter((b) => b.previousConnection && !b.isShadow());
      if (all.length) r.pick(all).setDisabledReason(true, "MANUALLY_DISABLED");
      if (all.length) r.pick(all).setCommentText("check this\nsecond line");
    }
    const c = finish(ctx, `random ${program}`, ws);
    if (c) out.push(c);
  }
  return out;
}

// ── 4. The web app's tests ───────────────────────────────────────────────────────────────────

/** Spec files whose workspaces become golden cases. */
const RECORDED_SPECS = ["codegen", "forever", "lvgl", "neopixel", "pins", "netBlocks", "toolboxDefaults", "remote", "scene"]
  .map((name) => `tests/${name}.spec.ts`);

/** Runs the specs with desktop-codegen-record.ts, which writes what workspaceToPython() saw. */
let testsRecorded = null;
function recordTests() {
  testsRecorded ??= recordSpecs(RECORDED_SPECS, "codegen");
  return testsRecorded;
}

/** Spec files whose Python → blocks translations become golden cases. */
const TO_BLOCKS_SPECS = ["pythonToBlocks", "forever", "netBlocks", "remote", "projects"].map((name) => `tests/${name}.spec.ts`);

function recordToBlocksTests() {
  return recordSpecs(TO_BLOCKS_SPECS, "toBlocks");
}

async function recordSpecs(specs, kind) {
  const { startVitest } = await import("vitest/node");
  const outDir = await fs.mkdtemp(path.join(os.tmpdir(), "b2op-codegen-"));
  process.env.B2OP_CODEGEN_RECORD = outDir;
  process.env.B2OP_CODEGEN_RECORD_KIND = kind;
  const log = console.log;
  try {
    const vitest = await startVitest("test", specs, {
      root: REPO_ROOT,
      watch: false,
      reporters: [{}],
      setupFiles: ["tests/setup.ts", "scripts/desktop-codegen-record.ts"],
      fileParallelism: false,
    });
    const failed = vitest?.state.getCountOfFailedTests() ?? 1;
    await vitest?.close();
    if (failed) throw new Error(`${failed} recorded tests failed`);
    const cases = [];
    const seen = new Set();
    for (const spec of specs) {
      const file = path.join(outDir, path.basename(spec) + ".json");
      const recorded = JSON.parse(await fs.readFile(file, "utf8"));
      for (const c of recorded) {
        const key = JSON.stringify([c.workspace, c.python, c.scenes, c.remotes]);
        if (seen.has(key)) continue;
        seen.add(key);
        cases.push(c);
      }
    }
    return { cases };
  } finally {
    console.log = log;
    delete process.env.B2OP_CODEGEN_RECORD;
    delete process.env.B2OP_CODEGEN_RECORD_KIND;
    await fs.rm(outDir, { recursive: true, force: true });
  }
}

// ── Python → blocks ──────────────────────────────────────────────────────────────────────────

/** The Python of every golden case and the examples, translated back by the web app. */
async function collectToBlocks(load) {
  const generated = await collect(load);
  const tests = await recordTests();
  const examples = [];
  const dir = path.join(REPO_ROOT, "public/examples");
  for (const name of (await fs.readdir(dir, { recursive: true })).sort()) {
    if (name.endsWith(".py")) examples.push({ name: `example ${name}`, python: await fs.readFile(path.join(dir, name), "utf8") });
  }
  const sources = [
    ...examples.map((e) => ({ ...e, context: { scenes: [], remotes: [] } })),
    ...generated.blocks.cases.map((c) => ({ name: c.name, python: c.python, context: generated.blocks.context })),
    ...generated.random.cases.map((c) => ({ name: c.name, python: c.python, context: generated.random.context })),
    ...tests.cases.map((c) => ({ name: c.name, python: c.python, context: { scenes: c.scenes, remotes: c.remotes } })),
  ];
  return withOwnServer((serverLoad) => withFixedRandom(async () => {
    const Blockly = require("blockly/core");
    const i18next = (await import("i18next")).default;
    await serverLoad("/src/i18n/index.ts");
    await i18next.changeLanguage("en");
    restoreGenerator();
    const blocks = await serverLoad("/src/blocks/index.ts");
    registerAgain(Blockly, () => blocks.registerAllBlocks());
    const toBlocks = await serverLoad("/src/codegen/pythonToBlocks/index.ts");
    const { sameProgram } = await serverLoad("/src/codegen/translate.ts");
    const { setScenes } = await serverLoad("/src/scene/registry.ts");
    const { setRemoteSymbols } = await serverLoad("/src/remote/registry.ts");
    const { DEVICE_VAR_NAMES } = await serverLoad("/src/blocks/setup.ts");
    const { NET_HANDLER_PARAMS } = await serverLoad("/src/blocks/defs/net.ts");
    const base = new Set([...PRISTINE.reserved.split(","), ...DEVICE_VAR_NAMES, ...NET_HANDLER_PARAMS]);
    const cases = [];
    const skipped = [];
    for (const src of sources) {
      setScenes(src.context.scenes.map((s) => ({ ...s, fileId: `${s.module}.py`, path: `${s.module.replace(/\./g, "/")}.py` })));
      setRemoteSymbols(src.context.remotes.map((r) => ({ ...r, kind: "slider", file: "controller.remote", uid: r.name })));
      let t;
      try {
        t = toBlocks.pythonToBlocks(src.python);
      } catch (e) {
        skipped.push(`${src.name}: ${e.message}`);
        continue;
      }
      const workspace = toBlocks.translationToWorkspace(t);
      const c = {
        name: src.name,
        python: src.python,
        scenes: src.context.scenes,
        remotes: src.context.remotes,
        reserved: [...python.pythonGenerator.nameDB_.reservedWords].filter((w) => !base.has(w)).sort(),
        workspace: JSON.stringify(workspace),
        hasRaw: toBlocks.translationHasRaw(t),
      };
      try {
        c.regen = toBlocks.generate(workspace);
        c.roundTripOk = sameProgram(c.regen, src.python, toBlocks.isBoilerplate);
      } catch (e) {
        // Blockly refuses the workspace (a block below one without a next connection, a value
        // of the wrong type): a fault of the web app's translator, kept to compare with.
        c.loadError = e.message.split("(id=")[0].trim();
      }
      cases.push(c);
    }
    if (skipped.length) console.warn(`toBlocks goldens: skipped ${skipped.length} cases:\n  ${skipped.join("\n  ")}`);
    return { cases };
  }));
}
