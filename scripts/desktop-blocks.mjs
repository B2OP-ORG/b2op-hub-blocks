// Block data for the desktop app's block editor (desktop/src/blocks/), exported from headless
// Blockly with the web app's own definitions. Used by export-desktop.mjs.
//
// Blockly itself comes from Node (blocklyNodePlugin): its Node build brings jsdom for XML, and
// one Blockly instance serves the web modules and this script alike.
//
// Files below desktop/data/generated/blocks/:
//   defs.json         language-free structure of every block type a workspace may contain
//   texts.<lang>.json rows of inputs with their labels, dropdown labels, tooltips, Blockly.Msg
//   toolbox.json      categories and their blocks with default shadows (texts as catalog keys)
//   features.json     board features each block needs
//   theme.json        block styles (all three colours), category and workspace colours
//   samples/*.json    workspaces with what Blockly makes of them after loading and saving
// and below desktop/tests/data/golden/:
//   blockShapes.json  inputs of blocks with changing shape, for given extra states

import { readFileSync } from "node:fs";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const require = createRequire(path.join(REPO_ROOT, "package.json"));

/** Languages with block texts: the same as the UI catalogs. */
export const BLOCK_LANGUAGES = ["en", "hu"];

/**
 * Serves `blockly` and `blockly/*` from Node's own module cache instead of letting vite
 * transform them. Blockly's Node entry points are CommonJS and load jsdom; vite's module
 * runner can't evaluate them, and Node's ESM loader can't see their named exports.
 */
export function blocklyNodePlugin() {
  const PREFIX = "\0blockly-node:";
  globalThis.__b2opBlocklyRequire = require;
  return {
    name: "b2op-blockly-node",
    enforce: "pre",
    resolveId: (id) => (/^blockly(\/|$)/.test(id) ? PREFIX + id : undefined),
    load(id) {
      if (!id.startsWith(PREFIX)) return undefined;
      const name = id.slice(PREFIX.length);
      const names = Object.keys(require(name)).filter((k) => /^[A-Za-z_$][\w$]*$/.test(k) && k !== "default");
      return `const m = globalThis.__b2opBlocklyRequire(${JSON.stringify(name)});\nexport default m;\nexport const { ${names.join(", ")} } = m;\n`;
    },
  };
}

// ── Collection ───────────────────────────────────────────────────────────────────────────────

/** Pictures the C++ side draws itself, by their data URI: "plus", "minus". */
let imageNames = new Map();
const imageName = (field) => imageNames.get(field.getValue()) ?? "";

/** One collection per vite server (`load` function): every block file comes from it. */
const collections = new WeakMap();

function collect(load) {
  if (!collections.has(load)) collections.set(load, collectBlockData(load));
  return collections.get(load);
}

/** Exporters for desktop/data/generated/ (see export-desktop.mjs). */
export const blockExporters = [
  { file: "blocks/defs.json", data: async (load) => (await collect(load)).defs },
  ...BLOCK_LANGUAGES.map((code) => ({ file: `blocks/texts.${code}.json`, data: async (load) => (await collect(load)).texts[code] })),
  { file: "blocks/toolbox.json", data: async (load) => (await collect(load)).toolbox },
  { file: "blocks/features.json", data: async (load) => (await collect(load)).features },
  { file: "blocks/theme.json", data: async (load) => (await collect(load)).theme },
  ...SAMPLE_NAMES().map((name) => ({ file: `blocks/samples/${name}.json`, data: async (load) => (await collect(load)).samples[name] })),
];

/** Exporters for desktop/tests/data/golden/. */
export const blockGoldenExporters = [
  { file: "blockShapes.json", data: async (load) => (await collect(load)).shapes },
  { file: "blockLayouts.json", data: async (load) => (await collect(load)).layouts },
  { file: "blockEdits.json", data: async (load) => (await collect(load)).edits },
];

function SAMPLE_NAMES() {
  return ["toolbox", "allTypes", "mutations", "program", "legacy", "comments", "filled"];
}

/** Mini blocks of Blockly's mutator dialogs: they never occur in a saved workspace. */
const MUTATOR_ONLY = new Set([
  "controls_if_if", "controls_if_elseif", "controls_if_else", "lists_create_with_container", "lists_create_with_item",
  "text_create_join_container", "text_create_join_item", "procedures_mutatorcontainer", "procedures_mutatorarg",
]);

/** Math.random with a fixed seed while `fn` runs: Blockly's ids become the same every time. */
export async function withFixedRandom(fn) {
  const original = Math.random;
  let state = 0x2545f491;
  Math.random = () => {
    state ^= state << 13; state >>>= 0;
    state ^= state >>> 17;
    state ^= state << 5; state >>>= 0;
    return state / 0x100000000;
  };
  try {
    return await fn();
  } finally {
    Math.random = original;
  }
}

async function collectBlockData(load) {
  return withFixedRandom(async () => {
    const Blockly = require("blockly/core");
    const i18next = (await import("i18next")).default;
    await load("/src/i18n/index.ts");
    const languages = await load("/src/i18n/languages.ts");
    // Toolbox texts as catalog keys ("cimode"): its default shadows are evaluated on import.
    await i18next.changeLanguage("cimode");
    const toolboxModule = await load("/src/blocks/toolbox.ts");
    const toolboxRaw = toolboxModule.buildToolbox(true, null);
    // The NeoPixel category's blocks (without a strip; the app fills in the field), as its
    // flyout lists them for a board that has everything.
    const noStrips = { getVariableMap: () => ({ getVariablesOfType: () => [] }) };
    const neopixelBlocks = toolboxModule.neopixelFlyout(noStrips, null).filter((item) => item.kind === "block");
    for (const item of toolboxRaw.contents) if (item.custom === toolboxModule.NEOPIXEL_CATEGORY) item.contents = neopixelBlocks;
    // The scene category's blocks with their shadows, as its flyout lists them when the project
    // has a scene with a widget of every kind (the app picks the scene and widgets itself).
    const sceneModel = await load("/src/scene/model.ts");
    const sceneRegistry = await load("/src/scene/registry.ts");
    sceneRegistry.setScenes([{ module: "SCENE", fileId: "x", path: "SCENE.py",
      widgets: Object.keys(sceneModel.KIND_LABEL).map((kind) => ({ name: kind, kind })) }]);
    const sceneBlocks = toolboxModule.sceneFlyout().filter((item) => item.kind === "block");
    sceneRegistry.setScenes([]);
    for (const item of toolboxRaw.contents) if (item.custom === "SCENES") item.contents = sceneBlocks;
    const basicCategories = toolboxModule.buildToolbox(false, null).contents.map((c) => c.toolboxitemid).filter(Boolean);
    const { KNOWN_BOARD_FEATURES } = await load("/src/device/protocol/boardCaps.ts");
    const categoryNeeds = dynamicCategoryNeeds(toolboxModule, toolboxRaw);
    const defaultShadow = toolboxModule.defaultShadow;
    await i18next.changeLanguage("en");

    const blocks = await load("/src/blocks/index.ts");
    registerAgain(Blockly, () => blocks.registerAllBlocks());
    const fieldClasses = {
      pin: (await load("/src/blocks/defs/pins.ts")).FieldPin,
      remote_name: (await load("/src/blocks/defs/remote.ts")).FieldRemoteName,
      scene_ref: (await load("/src/blocks/defs/scene.ts")).FieldSceneRef,
      hub_name: (await load("/src/blocks/defs/net.ts")).FieldHubName,
    };
    const { friendlyTheme } = await load("/src/ui/editor/blocklyTheme.ts");
    const { PLUS_IMAGE, MINUS_IMAGE } = await load("/src/blocks/plusMinus.ts");
    imageNames = new Map([[PLUS_IMAGE, "plus"], [MINUS_IMAGE, "minus"]]);
    const boardFeatures = await load("/src/blocks/boardFeatures.ts");
    const { migrateWorkspaceState } = await load("/src/blocks/migrate.ts");
    const textModule = await load("/src/blocks/generators/text.ts");

    // The JSON definition each block was made from (built-in or custom).
    const jsonOf = new WeakMap();
    const jsonInit = Blockly.Block.prototype.jsonInit;
    Blockly.Block.prototype.jsonInit = function (json) {
      jsonOf.set(this, json);
      return jsonInit.call(this, json);
    };
    try {
      const types = Object.keys(Blockly.Blocks).filter((t) => !MUTATOR_ONLY.has(t)).sort();
      const ctx = { Blockly, fieldClasses, jsonOf };

      const perLanguage = {};
      const messagesOf = {};
      for (const code of BLOCK_LANGUAGES) {
        await switchLanguage(code, { Blockly, i18next, languages, blocks, i18n: textModule });
        perLanguage[code] = types.map((type) => describeBlock(type, ctx));
        messagesOf[code] = blocklyMessages(Blockly);
      }
      await switchLanguage("en", { Blockly, i18next, languages, blocks, i18n: textModule });

      const defs = buildDefs(perLanguage.en);
      const texts = Object.fromEntries(BLOCK_LANGUAGES.map((code) => [code, buildTexts(code, perLanguage[code], messagesOf[code])]));
      const theme = buildTheme(defs, friendlyTheme, toolboxRaw, Blockly);
      const advanced = blocks.BLOCK_DEFS.filter((d) => d.advanced).map((d) => d.type).sort();
      const toolbox = buildToolboxFile(toolboxRaw, types, { advanced, basicCategories });
      toolbox.defaultShadows = buildDefaultShadows(types, perLanguage, defaultShadow);
      const features = buildFeatures(types, boardFeatures, KNOWN_BOARD_FEATURES, categoryNeeds);
      const shapes = buildShapes(ctx);
      const { fillAllShadows } = await load("/src/blocks/autoShadow.ts");
      const samples = buildSamples({ Blockly, toolbox, types, migrateWorkspaceState, fillAllShadows, t: i18next.getFixedT("en") });
      const layouts = await buildLayouts(Blockly, friendlyTheme, samples);
      const edits = await buildEdits(Blockly);
      return { defs, texts, toolbox, features, theme, shapes, samples, layouts, edits };
    } finally {
      Blockly.Block.prototype.jsonInit = jsonInit;
    }
  });
}

/**
 * Runs `register` while names that are already registered may be registered again. Blockly is
 * one instance for the whole process, but every vite server evaluates the web modules anew.
 */
export function registerAgain(Blockly, register) {
  const { Extensions, fieldRegistry } = Blockly;
  const extension = Extensions.register;
  const field = fieldRegistry.register;
  const warn = console.warn;
  // "Block definition … overwrites previous definition."
  console.warn = () => {};
  Extensions.register = (name, fn) => {
    if (Extensions.isRegistered(name)) Extensions.unregister(name);
    extension(name, fn);
  };
  fieldRegistry.register = (name, cls) => {
    fieldRegistry.unregister(name);
    field(name, cls);
  };
  try {
    register();
  } finally {
    Extensions.register = extension;
    fieldRegistry.register = field;
    console.warn = warn;
  }
}

/**
 * Makes `code` the language of the web modules and of Blockly. Custom blocks take their texts
 * when they are defined, so they are defined again.
 */
async function switchLanguage(code, { Blockly, i18next, languages, blocks, i18n }) {
  if (code !== "en" && !i18next.hasResourceBundle(code, "translation")) {
    const info = languages.languageInfo(code);
    i18next.addResourceBundle(code, "translation", await info.messages(), true, true);
  }
  await i18next.changeLanguage(code);
  const blocklyMessages = code === "en" ? require("blockly/msg/en") : await languages.languageInfo(code).blockly();
  Blockly.setLocale({ ...require("blockly/msg/en"), ...blocklyMessages });
  // Blockly warns about every type it replaces; that is the point here.
  const warn = console.warn;
  console.warn = () => {};
  try {
    Blockly.defineBlocksWithJsonArray(blocks.BLOCK_DEFS.map(blocks.localizeBlock));
  } finally {
    console.warn = warn;
  }
  // The new definitions lost relaxTextInputs(); the built-in ones keep it, and relaxing them
  // again changes nothing.
  i18n.relaxTextInputs();
}

// ── One block ────────────────────────────────────────────────────────────────────────────────

const INPUT_TYPES = { 1: "value", 3: "statement", 5: "dummy", 7: "end_row" };
const ALIGN = { [-1]: "left", 0: "centre", 1: "right" };

function inputType(input) {
  const type = INPUT_TYPES[input.type];
  if (!type) throw new Error(`Input "${input.name}" of "${input.getSourceBlock().type}": unknown input type ${input.type}`);
  return type;
}

/** The kind of field and its language-free settings. Unknown kinds stop the export. */
function describeField(field, { Blockly, fieldClasses }) {
  const f = field;
  if (f instanceof fieldClasses.pin) return { type: "pin", adc: f.adcOnly };
  if (f instanceof fieldClasses.remote_name) return { type: "remote_name", role: f.role, ...(f.valueKind ? { valueKind: f.valueKind } : {}) };
  if (f instanceof fieldClasses.scene_ref) return { type: "scene_ref", what: f.what, kinds: f.kinds };
  if (f instanceof fieldClasses.hub_name) return { type: "hub_name" };
  if (f instanceof Blockly.FieldVariable) {
    return { type: "variable", variableTypes: f.variableTypes ?? null, defaultType: f.getDefaultType() };
  }
  if (f instanceof Blockly.FieldDropdown) {
    if (typeof f.menuGenerator_ === "function") throw new Error(`Dropdown "${f.name}" of "${f.getSourceBlock().type}": computed options are not supported`);
    return { type: "dropdown" };
  }
  if (f instanceof Blockly.FieldLabelSerializable) return { type: "label_serializable" };
  if (f instanceof Blockly.FieldLabel) return { type: "label" };
  if (f instanceof Blockly.FieldNumber) {
    const out = { type: "number" };
    if (f.min_ !== -Infinity) out.min = f.min_;
    if (f.max_ !== Infinity) out.max = f.max_;
    if (f.precision_) out.precision = f.precision_;
    return out;
  }
  if (f instanceof Blockly.FieldTextInput) return { type: "text" };
  if (f instanceof Blockly.FieldCheckbox) return { type: "checkbox" };
  if (f instanceof Blockly.FieldImage) return { type: "image", width: f.getSize().width, height: f.getSize().height };
  throw new Error(`Field "${f.name}" of "${f.getSourceBlock().type}": unknown kind ${f.constructor.name}`);
}

/** Saved value of a field, as in Blockly's JSON (variables by name, not id). */
function fieldValue(field, Blockly) {
  if (field instanceof Blockly.FieldImage) return imageName(field) || field.getText();
  // The name a new block's variable gets; "" for a fresh name (i, j, k, …).
  if (field instanceof Blockly.FieldVariable) return field.defaultVariableName ?? "";
  if (field instanceof Blockly.FieldLabel && !(field instanceof Blockly.FieldLabelSerializable)) return field.getValue();
  return field.saveState(true);
}

function tooltipOf(block) {
  const tip = typeof block.tooltip === "function" ? block.tooltip.call(block) : block.tooltip;
  return typeof tip === "string" ? tip : "";
}

/** Everything about a new block of `type` in the current language. */
function describeBlock(type, ctx) {
  const { Blockly, jsonOf } = ctx;
  const ws = new Blockly.Workspace();
  try {
    const block = ws.newBlock(type, "b");
    const json = jsonOf.get(block) ?? {};
    const rows = [];
    const fields = {};
    const options = {};
    const values = {};
    for (const input of block.inputList) {
      const items = [];
      for (const field of input.fieldRow) {
        const spec = describeField(field, ctx);
        if (spec.type === "label" && !field.name) {
          items.push(field.getValue());
          continue;
        }
        if (spec.type === "image" && !field.name) {
          // Decoration, such as the quotes of text_prompt, or a plus or minus button.
          items.push({ image: { width: spec.width, height: spec.height, alt: field.getText(), src: imageName(field) } });
          continue;
        }
        if (!field.name) throw new Error(`"${type}": field of kind ${spec.type} without a name`);
        fields[field.name] = spec;
        items.push({ field: field.name });
        values[field.name] = fieldValue(field, Blockly);
        if (spec.type === "dropdown") options[field.name] = field.getOptions(false).map(([label, value]) => {
          if (typeof label !== "string") throw new Error(`"${type}".${field.name}: image options are not supported`);
          return [label, value];
        });
      }
      const row = { type: inputType(input) };
      if (input.name) row.name = input.name;
      if (input.align !== -1) row.align = ALIGN[input.align];
      if (input.connection) row.check = input.connection.getCheck() ?? null;
      row.items = items;
      rows.push(row);
    }
    // Tooltips that follow a dropdown (Blockly's buildTooltipForDropdown).
    let tooltip = tooltipOf(block);
    for (const [name, opts] of Object.entries(options)) {
      const field = block.getField(name);
      const byValue = {};
      for (const [, value] of opts) {
        field.setValue(value);
        byValue[value] = tooltipOf(block);
      }
      field.setValue(values[name]);
      if (new Set(Object.values(byValue)).size > 1) {
        tooltip = { field: name, values: byValue };
        break;
      }
    }
    const saved = Blockly.serialization.blocks.save(block, { saveIds: false });
    return {
      type,
      rows,
      fields,
      options,
      values,
      tooltip,
      helpUrl: typeof block.helpUrl === "function" ? block.helpUrl() : block.helpUrl ?? "",
      output: block.outputConnection ? { check: block.outputConnection.getCheck() ?? null } : undefined,
      previous: block.previousConnection ? { check: block.previousConnection.getCheck() ?? null } : undefined,
      next: block.nextConnection ? { check: block.nextConnection.getCheck() ?? null } : undefined,
      outputShape: block.getOutputShape?.() ?? null,
      inputsInline: block.inputsInline,
      style: block.getStyleName() || null,
      colour: block.getStyleName() ? null : block.getColour(),
      hat: block.hat ?? null,
      mutator: json.mutator ?? null,
      extensions: json.extensions ?? [],
      extraState: saved.extraState,
      hasExtraState: !!(block.saveExtraState || block.mutationToDom),
      contextMenu: block.contextMenu !== false,
    };
  } finally {
    ws.dispose();
  }
}

// ── Files ────────────────────────────────────────────────────────────────────────────────────

function buildDefs(english) {
  const out = {};
  for (const d of english) {
    const def = {};
    if (d.output) def.output = d.output;
    if (d.previous) def.previous = d.previous;
    if (d.next) def.next = d.next;
    if (d.outputShape !== null) def.outputShape = d.outputShape;
    if (d.inputsInline !== undefined) def.inputsInline = d.inputsInline;
    def.style = d.style ?? styleNameOfColour(d.colour);
    if (d.hat) def.hat = d.hat;
    // Inputs with a connection; the rows of each language say where they are.
    def.inputs = Object.fromEntries(d.rows.filter((r) => r.name && r.check !== undefined).map((r) => [r.name, { type: r.type, check: r.check }]));
    def.fields = d.fields;
    const values = Object.fromEntries(Object.entries(d.values).filter(([name]) => !["variable", "label_serializable", "label"].includes(d.fields[name].type)));
    if (Object.keys(values).length) def.values = values;
    if (d.hasExtraState) def.extraState = d.extraState ?? null;
    if (d.mutator) def.mutator = d.mutator;
    if (d.extensions.length) def.extensions = d.extensions;
    if (!d.contextMenu) def.contextMenu = false;
    out[d.type] = def;
  }
  return { blockly: JSON.parse(readFileSync(path.join(REPO_ROOT, "node_modules/blockly/package.json"), "utf8")).version, types: out };
}

/** Block colour given as a colour, not a style: its style name, as Blockly's renderer names it. */
function styleNameOfColour(colour) {
  return `auto_${colour}`;
}

/** Blockly.Msg as it is now, sorted. */
function blocklyMessages(Blockly) {
  const messages = {};
  for (const key of Object.keys(Blockly.Msg).sort()) {
    const text = Blockly.Msg[key];
    if (typeof text === "string") messages[key] = text;
  }
  return messages;
}

function buildTexts(code, described, messages) {
  const blocks = {};
  for (const d of described) {
    const entry = { rows: d.rows.map(({ check: _check, ...row }) => row) };
    if (Object.keys(d.options).length) entry.options = d.options;
    const values = Object.fromEntries(Object.entries(d.values).filter(([name]) => ["variable", "label_serializable", "label"].includes(d.fields[name].type)));
    if (Object.keys(values).length) entry.values = values;
    if (d.tooltip) entry.tooltip = d.tooltip;
    if (d.helpUrl) entry.helpUrl = d.helpUrl;
    blocks[d.type] = entry;
  }
  return { language: code, blocks, messages };
}

const toHex = (Blockly, colour) => Blockly.utils.parsing.parseBlockColour(colour).hex;

function buildTheme(defs, theme, toolboxRaw, Blockly) {
  const constants = new Blockly.zelos.ConstantProvider();
  constants.blockStyles = {};
  const blockStyles = {};
  const styleNames = [...new Set(Object.values(defs.types).map((d) => d.style))].sort();
  for (const name of styleNames) {
    const given = name.startsWith("auto_") ? { colourPrimary: name.slice(5) } : theme.blockStyles[name];
    if (!given) throw new Error(`Block style "${name}" is not in the theme`);
    const style = constants.validatedBlockStyle_(given);
    blockStyles[name] = { primary: style.colourPrimary, secondary: style.colourSecondary, tertiary: style.colourTertiary, ...(style.hat ? { hat: style.hat } : {}) };
  }
  const categoryStyles = {};
  for (const [name, style] of Object.entries(theme.categoryStyles)) categoryStyles[name] = toHex(Blockly, style.colour);
  const component = {};
  for (const [key, value] of Object.entries(theme.componentStyles)) component[key] = typeof value === "string" ? value.toLowerCase() : value;
  return {
    blockStyles,
    categoryStyles,
    components: component,
    font: { family: theme.fontStyle.family, weight: Number(theme.fontStyle.weight), size: theme.fontStyle.size },
    startHats: !!theme.startHats,
    // From BlocklyView.tsx.
    grid: { spacing: 25, length: 3, colour: "#e2dcce" },
    zoom: { start: 0.9, min: 0.4, max: 2 },
  };
}

/** Category colours: a hue, a colour or a category style → "#rrggbb". */
function categoryColour(Blockly, item) {
  if (item.colour !== undefined) return toHex(Blockly, String(item.colour));
  return null;
}

function buildToolboxFile(raw, types, { advanced, basicCategories }) {
  const Blockly = require("blockly/core");
  const known = new Set(types);
  const checkBlock = (b) => {
    if (!known.has(b.type)) throw new Error(`Toolbox block "${b.type}" is not a known type`);
    for (const c of Object.values(b.inputs ?? {})) {
      if (c.shadow) checkBlock(c.shadow);
      if (c.block) checkBlock(c.block);
    }
  };
  const textKey = (value) => (typeof value === "string" && value.startsWith("toolbox.") ? { key: value } : value);
  /** Field values that are catalog keys (cimode) become { key }. */
  const keys = (state) => {
    const out = { ...state };
    if (out.fields) out.fields = Object.fromEntries(Object.entries(out.fields).map(([k, v]) => [k, textKey(v)]));
    if (out.inputs) out.inputs = Object.fromEntries(Object.entries(out.inputs).map(([k, c]) => [k, Object.fromEntries(Object.entries(c).map(([w, b]) => [w, keys(b)]))]));
    return out;
  };
  const categories = [];
  for (const item of raw.contents) {
    if (item.kind === "sep") {
      categories.push({ kind: "separator" });
      continue;
    }
    const id = item.toolboxitemid.replace(/^toolbox-/, "");
    const out = { kind: "category", id, name: `toolbox.categories.${id}` };
    const colour = categoryColour(Blockly, item);
    if (colour) out.colour = colour;
    if (item.categorystyle) out.style = item.categorystyle;
    if (item.custom) out.custom = item.custom;
    if (!basicCategories.includes(item.toolboxitemid)) out.advancedOnly = true;
    if (item.contents) {
      out.contents = item.contents.map((entry) => {
        if (entry.kind !== "block") throw new Error(`Toolbox entry of kind "${entry.kind}" is not supported`);
        const { kind: _kind, ...state } = entry;
        checkBlock(state);
        return keys(state);
      });
    }
    categories.push(out);
  }
  // Blocks marked `advanced` are shown with "Show advanced blocks" only.
  return { categories, advanced };
}

/**
 * Shadows src/blocks/toolbox.ts gives particular inputs (INPUT_DEFAULTS), by type and input.
 * Other empty value inputs get one by their check (see defaultShadow there). Texts are catalog
 * keys ({ key }), as the module was loaded with keys for texts.
 */
function buildDefaultShadows(types, perLanguage, defaultShadow) {
  const names = new Set();
  for (const described of Object.values(perLanguage)) for (const d of described) for (const row of d.rows) if (row.name) names.add(row.name);
  for (let i = 0; i < 10; i++) for (const prefix of ["ADD", "IF", "DO", "ARG", "AT"]) names.add(prefix + i);
  const out = {};
  for (const type of types) {
    for (const input of [...names].sort()) {
      // A check no rule knows: only the explicit table answers.
      const shadow = defaultShadow(type, input, ["\u0000"]);
      if (!shadow) continue;
      out[type] ??= {};
      out[type][input] = keysOf(shadow);
    }
  }
  return out;
}

/** Field values that are catalog keys ("toolbox.…", from cimode) become { key }. */
function keysOf(state) {
  const out = { ...state };
  if (out.fields) out.fields = Object.fromEntries(Object.entries(out.fields).map(([k, v]) => [k, typeof v === "string" && v.startsWith("toolbox.") ? { key: v } : v]));
  return out;
}

/** Each dynamic category: board (feature list) → whether the toolbox has it. */
function dynamicCategoryNeeds(toolboxModule, raw) {
  const built = new Map();
  const categoriesFor = (set) => {
    const key = [...set].sort().join(",");
    if (!built.has(key)) built.set(key, new Set(toolboxModule.buildToolbox(true, boardWith(set)).contents.map((x) => x.toolboxitemid)));
    return built.get(key);
  };
  return Object.fromEntries(raw.contents.filter((c) => c.custom).map((c) => [c.toolboxitemid.replace(/^toolbox-/, ""),
    (set) => categoriesFor(set).has(c.toolboxitemid)]));
}

/** A board with the features of `set`; "pins" stands for a table of free GPIOs. */
function boardWith(set) {
  return { label: "", features: set.filter((f) => f !== "pins"), pins: set.includes("pins") ? [{ gpio: 1, adc: true, pwm: true, strapping: false, label: "" }] : [] };
}

/** Every subset of `all`. */
function subsets(all) {
  return Array.from({ length: 1 << all.length }, (_, mask) => all.filter((_, i) => mask & (1 << i)));
}

/**
 * The rule behind `ok` (feature set → allowed) as features that are all needed plus groups
 * of which one is enough. Fails when the rule has another form.
 */
function deriveRule(all, ok, what) {
  const without = (...fs) => all.filter((x) => !fs.includes(x));
  const required = all.filter((f) => !ok(without(f)));
  const optional = without(...required);
  const groups = [];
  for (let i = 0; i < optional.length; i++) {
    for (let j = i + 1; j < optional.length; j++) {
      const pair = [optional[i], optional[j]];
      if (ok(without(...pair))) continue;
      const group = groups.find((g) => g.includes(pair[0]) || g.includes(pair[1]));
      if (group) { for (const f of pair) if (!group.includes(f)) group.push(f); } else groups.push(pair);
    }
  }
  const rule = {};
  if (required.length) rule.all = required;
  if (groups.length) rule.any = groups;
  // Check the rule on every combination of the features it names, with all others there and
  // with none of them.
  const named = [...required, ...groups.flat()];
  const others = all.filter((f) => !named.includes(f));
  for (const set of subsets(named)) {
    for (const rest of [others, []]) {
      const board = [...set, ...rest];
      const has = (f) => board.includes(f);
      const expected = (rule.all ?? []).every(has) && (rule.any ?? []).every((g) => g.some(has));
      if (expected !== ok(board)) throw new Error(`features.json can't express the board rule of ${what} (board: ${board.join(", ") || "nothing"})`);
    }
  }
  return rule;
}

function buildFeatures(types, boardFeatures, known, categoryNeeds) {
  const { missingFeatures } = boardFeatures;
  const all = [...known, "pins"];
  const blocks = {};
  for (const type of types) {
    const rule = deriveRule(all, (set) => missingFeatures(type, boardWith(set)).length === 0, `"${type}"`);
    if (!rule.all && !rule.any) continue;
    const entry = {};
    if (rule.all) entry.all = rule.all;
    // What the web app's warning names when none of a group is there.
    if (rule.any) entry.any = rule.any.map((features) => ({ features, report: missingFeatures(type, boardWith(all.filter((x) => !features.includes(x)))).filter((f) => features.includes(f)) }));
    blocks[type] = entry;
  }
  const categories = {};
  for (const [id, has] of Object.entries(categoryNeeds)) {
    const rule = deriveRule(all, has, `category "${id}"`);
    if (rule.all || rule.any) categories[id] = rule;
  }
  return { features: all, blocks, categories };
}

// ── Blocks with changing shape ───────────────────────────────────────────────────────────────

const SHAPES = [
  ["controls_if", [{ elseIfCount: 1 }, { hasElse: true }, { elseIfCount: 2, hasElse: true }]],
  ["text_join", [{ itemCount: 0 }, { itemCount: 1 }, { itemCount: 4 }]],
  ["lists_create_with", [{ itemCount: 0 }, { itemCount: 1 }, { itemCount: 5 }]],
  ["procedures_defnoreturn", [{ params: [{ name: "x", id: "vx", argId: "ax" }] }, { params: [{ name: "x", id: "vx", argId: "ax" }, { name: "y", id: "vy", argId: "ay" }] },
    { params: [{ name: "x", id: "vx" }] }]],
  ["procedures_defreturn", [{ params: [{ name: "x", id: "vx", argId: "ax" }] }, { hasStatements: false }]],
  ["procedures_callnoreturn", [{ name: "f", params: ["x"] }, { name: "g", params: ["x", "y"] }]],
  ["procedures_callreturn", [{ name: "f", params: [] }, { name: "g", params: ["x", "y"] }]],
  ["procedures_ifreturn", ['<mutation value="0"></mutation>', '<mutation value="1"></mutation>']],
  ["lists_getIndex", ['<mutation statement="true" at="true"></mutation>', '<mutation statement="false" at="false"></mutation>', '<mutation statement="true" at="false"></mutation>']],
  ["lists_setIndex", ['<mutation at="false"></mutation>']],
  ["lists_getSublist", ['<mutation at1="false" at2="true"></mutation>', '<mutation at1="true" at2="false"></mutation>', '<mutation at1="false" at2="false"></mutation>']],
  ["text_charAt", ['<mutation at="false"></mutation>']],
  ["text_getSubstring", ['<mutation at1="false" at2="true"></mutation>', '<mutation at1="false" at2="false"></mutation>']],
  ["math_number_property", ['<mutation divisor_input="true"></mutation>']],
  ["math_on_list", ['<mutation op="MODE"></mutation>', '<mutation op="SUM"></mutation>']],
  ["lists_split", ['<mutation mode="JOIN"></mutation>', '<mutation mode="SPLIT"></mutation>']],
  ["text_prompt_ext", ['<mutation type="NUMBER"></mutation>']],
  ["text_prompt", ['<mutation type="NUMBER"></mutation>']],
];

/** Inputs of the shape-changing blocks after loading an extra state, in English. */
function buildShapes(ctx) {
  const { Blockly } = ctx;
  const out = [];
  for (const [type, states] of SHAPES) {
    for (const extraState of states) {
      const ws = new Blockly.Workspace();
      ws.getVariableMap().createVariable("x", "", "vx");
      ws.getVariableMap().createVariable("y", "", "vy");
      try {
        const block = Blockly.serialization.blocks.append({ type, id: "b", extraState }, ws);
        out.push({
          type,
          extraState,
          inputs: block.inputList.map((input) => {
            const row = { type: inputType(input) };
            if (input.name) row.name = input.name;
            if (input.align !== -1) row.align = ALIGN[input.align];
            if (input.connection) row.check = input.connection.getCheck() ?? null;
            row.items = input.fieldRow.map((f) => (f.name ? { field: f.name }
              : f instanceof Blockly.FieldImage ? { image: { width: f.getSize().width, height: f.getSize().height, alt: f.getText(), src: imageName(f) } }
              : f.getValue()));
            return row;
          }),
          output: block.outputConnection ? { check: block.outputConnection.getCheck() ?? null } : null,
          saved: Blockly.serialization.blocks.save(block, { saveIds: false }).extraState ?? null,
        });
      } finally {
        ws.dispose();
      }
    }
  }
  return out;
}

// ── Rendered layouts ─────────────────────────────────────────────────────────────────────────

/** Text width per character and font metrics of the layout golden file (also in the C++ test). */
const FAKE_CHAR_WIDTH = 8;
const FAKE_TEXT_HEIGHT = 23;
const FAKE_TEXT_BASELINE = 18;

/** An SVG path as tokens: letters and numbers, commas and spacing gone. */
const pathTokens = (d) => (d ?? "").replace(/,/g, " ").trim().split(/\s+/).filter(Boolean).join(" ");

/**
 * Blockly's zelos renderer in jsdom, with text 8 units per character: sizes, outlines, field
 * boxes, connection offsets and positions of the sample blocks, for the C++ layout to match.
 */
async function buildLayouts(Blockly, theme, samples) {
  const { JSDOM } = require("jsdom");
  const dom = new JSDOM(`<!DOCTYPE html><html><body><div id="host" style="width:800px;height:600px"></div></body></html>`, { pretendToBeVisual: true });
  const w = dom.window;
  w.HTMLCanvasElement.prototype.getContext = () => ({ font: "", measureText: (text) => ({ width: [...text].length * FAKE_CHAR_WIDTH }) });
  Object.defineProperty(w.HTMLElement.prototype, "offsetTop", {
    get() {
      // measureFontMetrics(): a 1px block next to a span, aligned by baseline, then by bottom.
      const parent = this.parentElement;
      if (!parent || parent.style.display !== "flex" || this.tagName === "SPAN") return 0;
      return parent.style.alignItems === "baseline" ? FAKE_TEXT_BASELINE : FAKE_TEXT_HEIGHT;
    },
  });
  w.SVGElement.prototype.getBBox = () => ({ x: 0, y: 0, width: 0, height: 0 });
  w.ResizeObserver = class { observe() {} unobserve() {} disconnect() {} };
  const names = ["window", "document", "navigator", "Element", "HTMLElement", "SVGElement", "Node", "getComputedStyle",
    "requestAnimationFrame", "cancelAnimationFrame", "ResizeObserver", "MutationObserver"];
  const saved = Object.fromEntries(names.map((n) => [n, Object.getOwnPropertyDescriptor(globalThis, n)]));
  for (const n of names) Object.defineProperty(globalThis, n, { value: w[n], configurable: true, writable: true });
  const out = {};
  const copies = {};
  const cleanUps = [];
  try {
    for (const name of ["toolbox", "allTypes", "mutations", "program", "comments"]) {
      const host = w.document.getElementById("host");
      // No sounds: Blockly would fetch them from the internet.
      const ws = Blockly.inject(host, { renderer: "zelos", theme, sounds: false });
      try {
        // Workspace comments don't render in jsdom; blocks are what counts here.
        const { workspaceComments: _comments, ...input } = structuredClone(samples[name].input);
        Blockly.serialization.workspaces.load(input, ws);
        Blockly.renderManagement.triggerQueuedRenders();
        const blocks = {};
        for (const block of ws.getAllBlocks(true)) {
          const xy = block.getRelativeToSurfaceXY();
          const entry = { x: xy.x, y: xy.y, width: block.width, height: block.height, childlessWidth: block.childlessWidth, path: pathTokens(block.pathObject.svgPath.getAttribute("d")) };
          const holes = {};
          for (const [input, element] of block.pathObject.outlines ?? []) holes[input] = pathTokens(element.getAttribute("d"));
          if (Object.keys(holes).length) entry.holes = holes;
          const fields = [];
          for (const input of block.inputList) {
            if (!input.isVisible()) continue;
            for (const field of input.fieldRow) {
              const root = field.getSvgRoot();
              const m = /translate\(([-\d.e]+),\s*([-\d.e]+)\)/.exec(root?.getAttribute("transform") ?? "");
              const size = field.getSize();
              fields.push({ name: field.name ?? "", x: m ? Number(m[1]) : 0, y: m ? Number(m[2]) : 0, width: size.width, height: size.height });
            }
          }
          entry.fields = fields;
          const connections = {};
          const at = (c) => { const o = c.getOffsetInBlock(); return [o.x, o.y]; };
          if (block.outputConnection) connections.output = at(block.outputConnection);
          if (block.previousConnection) connections.previous = at(block.previousConnection);
          if (block.nextConnection) connections.next = at(block.nextConnection);
          for (const input of block.inputList) if (input.connection && input.isVisible()) connections[input.name] = at(input.connection);
          entry.connections = connections;
          blocks[block.id] = entry;
        }
        out[name] = blocks;
        if (name === "program") {
          // What Ctrl+C puts on the clipboard: Blockly's toCopyData() of every block.
          for (const block of ws.getAllBlocks(true))
            if (!block.isShadow()) copies[block.id] = block.toCopyData().blockState;
        }
      } finally {
        ws.dispose();
      }
    }
    // "Clean up": where the stacks of the program go, also with one that can't move.
    for (const fixed of [null, 1]) {
      const host = w.document.getElementById("host");
      const ws = Blockly.inject(host, { renderer: "zelos", theme, sounds: false });
      try {
        const { workspaceComments: _comments, ...input } = structuredClone(samples.program.input);
        if (fixed !== null) input.blocks.blocks[fixed].movable = false;
        Blockly.serialization.workspaces.load(input, ws);
        Blockly.renderManagement.triggerQueuedRenders();
        ws.cleanUp();
        Blockly.renderManagement.triggerQueuedRenders();
        const positions = {};
        for (const block of ws.getTopBlocks(false)) {
          const xy = block.getRelativeToSurfaceXY();
          positions[block.id] = [xy.x, xy.y];
        }
        cleanUps.push({ immovable: fixed === null ? null : input.blocks.blocks[fixed].id, positions });
      } finally {
        ws.dispose();
      }
    }
  } finally {
    // Blockly finishes some work in timers (connection tracking, focus): let it run first.
    await new Promise((resolve) => setTimeout(resolve, 50));
    for (const n of names) {
      if (saved[n]) Object.defineProperty(globalThis, n, saved[n]);
      else delete globalThis[n];
    }
    w.close();
  }
  return { charWidth: FAKE_CHAR_WIDTH, textHeight: FAKE_TEXT_HEIGHT, textBaseline: FAKE_TEXT_BASELINE, samples: out, copies, cleanUps };
}

// ── Scripted edits ───────────────────────────────────────────────────────────────────────────

const stack = (...blocks) => {
  // a, b, c → a with b below, c below b
  let chain;
  for (let i = blocks.length - 1; i >= 0; i--) chain = chain ? { ...blocks[i], next: { block: chain } } : blocks[i];
  return chain;
};
const wait = (id, seconds) => ({ type: "hub_wait", id, inputs: { SECONDS: { shadow: { type: "math_number", id: `${id}-s`, fields: { NUM: seconds } } } } });
const negate = (id) => ({ type: "logic_negate", id });
const boolean = (id, value = "TRUE") => ({ type: "logic_boolean", id, fields: { BOOL: value } });
const workspaceOf = (...blocks) => ({ blocks: { languageVersion: 0, blocks: blocks.map((b, i) => ({ ...b, x: 40 + 300 * i, y: 40 })) }, variables: [{ name: "count", id: "v-count" }] });

/**
 * Edits as the block editor makes them, each one undoable step. Blockly runs them; the C++
 * Edits must give the same workspace after every step.
 */
const EDIT_SCRIPTS = [
  {
    name: "replace a shadow, unplug, undo and redo",
    start: workspaceOf(stack(wait("w1", 1), wait("w2", 2)), { type: "math_arithmetic", id: "m", inputs: { A: { shadow: { type: "math_number", id: "m-a", fields: { NUM: 1 } } } } }),
    steps: [
      { op: "connect", child: "m", parent: "w1", input: "SECONDS" }, { op: "undo" }, { op: "redo" },
      { op: "unplug", id: "m", heal: false }, { op: "undo" }, { op: "undo" }, { op: "redo" },
    ],
  },
  {
    name: "insert into a stack and heal",
    start: workspaceOf(stack(wait("a", 1), wait("b", 2), wait("c", 3)), wait("d", 4)),
    steps: [
      { op: "connect", child: "d", parent: "a", input: null }, { op: "undo" }, { op: "redo" },
      { op: "unplug", id: "b", heal: true }, { op: "undo" },
      { op: "delete", id: "d", heal: true }, { op: "delete", id: "c", heal: false }, { op: "undo" }, { op: "undo" },
    ],
  },
  {
    name: "a value block in the way moves into the new one",
    start: workspaceOf({ type: "controls_if", id: "if", inputs: { IF0: { block: negate("n1") } } }, negate("n2"), boolean("t")),
    steps: [
      { op: "connect", child: "n2", parent: "if", input: "IF0" }, { op: "connect", child: "t", parent: "if", input: "IF0" },
      { op: "undo" }, { op: "undo" }, { op: "redo" }, { op: "delete", id: "n2", heal: true }, { op: "undo" },
    ],
  },
  {
    name: "if: else if and else with the buttons",
    start: workspaceOf({ type: "controls_if", id: "if" }, boolean("b1"), boolean("b2"), wait("w1", 1), wait("w2", 2)),
    steps: [
      { op: "click", id: "if", field: "PLUS" }, { op: "click", id: "if", field: "PLUS" },
      { op: "connect", child: "b1", parent: "if", input: "IF1" }, { op: "connect", child: "b2", parent: "if", input: "IF2" },
      { op: "connect", child: "w1", parent: "if", input: "DO2" },
      { op: "click", id: "if", field: "MINUS1" }, { op: "click", id: "if", field: "PLUS_ELSE" },
      { op: "connect", child: "w2", parent: "if", input: "ELSE" }, { op: "click", id: "if", field: "MINUS_ELSE" },
      { op: "undo" }, { op: "undo" }, { op: "undo" }, { op: "undo" }, { op: "redo" }, { op: "redo" },
    ],
  },
  {
    name: "text join and list items",
    start: workspaceOf({ type: "text_join", id: "j", extraState: { itemCount: 2 } }, { type: "lists_create_with", id: "l", extraState: { itemCount: 0 } },
      { type: "text", id: "t1", fields: { TEXT: "a" } }),
    steps: [
      { op: "click", id: "j", field: "PLUS" }, { op: "connect", child: "t1", parent: "j", input: "ADD2" }, { op: "click", id: "j", field: "MINUS" },
      { op: "undo" }, { op: "click", id: "l", field: "PLUS" }, { op: "click", id: "l", field: "PLUS" }, { op: "click", id: "l", field: "MINUS" },
      { op: "undo" }, { op: "undo" },
    ],
  },
  {
    name: "function parameters",
    start: workspaceOf({ type: "procedures_defnoreturn", id: "f", fields: { NAME: "blink" } },
      { type: "procedures_callnoreturn", id: "c", extraState: { name: "blink" } }),
    steps: [
      { op: "click", id: "f", field: "PLUS" }, { op: "click", id: "f", field: "PLUS" },
      { op: "renameArg", id: "f", index: 0, value: "times" }, { op: "minusArg", id: "f", index: 1 },
      { op: "undo" }, { op: "undo" }, { op: "redo" },
    ],
  },
  {
    name: "fields that change the shape",
    start: workspaceOf({ type: "lists_getIndex", id: "g", fields: { MODE: "GET", WHERE: "FROM_START" },
      inputs: { AT: { block: { type: "math_number", id: "num", fields: { NUM: 3 } } } } }, stack(wait("w", 1))),
    steps: [
      { op: "field", id: "g", name: "WHERE", value: "FIRST" }, { op: "undo" }, { op: "field", id: "g", name: "MODE", value: "REMOVE" },
      { op: "connect", child: "g", parent: "w", input: null }, { op: "undo" }, { op: "undo" }, { op: "redo" },
      { op: "field", id: "w-s", name: "NUM", value: "2,5" }, { op: "undo" },
    ],
  },
  {
    name: "rename and delete variables",
    start: {
      blocks: {
        languageVersion: 0,
        blocks: [
          {
            type: "procedures_defnoreturn", id: "f", x: 40, y: 40,
            extraState: { params: [{ name: "x", id: "v-x", argId: "a-x" }] }, fields: { NAME: "blink", "a-x": "x" },
            inputs: { STACK: { block: stack(
              { type: "math_change", id: "ch", fields: { VAR: { id: "v-count" } }, inputs: { DELTA: { shadow: { type: "math_number", id: "ch-d", fields: { NUM: 1 } } } } },
              { type: "variables_set", id: "set", fields: { VAR: { id: "v-x" } } }) } },
          },
          { type: "procedures_callnoreturn", id: "c", x: 340, y: 40, extraState: { name: "blink", params: ["x"] } },
          { type: "variables_get", id: "g", x: 640, y: 40, fields: { VAR: { id: "v-count" } } },
        ],
      },
      variables: [{ name: "count", id: "v-count" }, { name: "x", id: "v-x" }],
    },
    steps: [
      { op: "renameVariable", name: "x", value: "speed" },
      { op: "renameVariable", name: "count", value: "Count" },
      { op: "deleteVariable", name: "count" }, { op: "undo" },
      // A function's parameter: refused.
      { op: "deleteVariable", name: "speed" },
    ],
  },
];

/** Runs the edit scripts in headless Blockly: the workspace after each step. */
async function buildEdits(Blockly) {
  const flush = () => new Promise((resolve) => setTimeout(resolve, 0));
  const strip = (state) => {
    // Where loose stacks end up depends on rendering; the structure must match.
    for (const b of state.blocks?.blocks ?? []) { delete b.x; delete b.y; }
    return state;
  };
  // Blockly asks before deleting a variable used more than once: yes. A refusal is an alert.
  Blockly.dialog.setConfirm((_message, callback) => callback(true));
  Blockly.dialog.setAlert((_message, callback) => callback?.());
  const out = [];
  for (const script of EDIT_SCRIPTS) {
    const ws = new Blockly.Workspace();
    try {
      Blockly.Events.disable();
      Blockly.serialization.workspaces.load(structuredClone(script.start), ws);
      Blockly.Events.enable();
      await flush();
      ws.clearUndo();
      const states = [];
      for (const step of script.steps) {
        const block = step.id ? ws.getBlockById(step.id) : null;
        const group = (fn) => { Blockly.Events.setGroup(true); try { fn(); } finally { Blockly.Events.setGroup(false); } };
        switch (step.op) {
          case "connect": {
            const child = ws.getBlockById(step.child);
            const parent = ws.getBlockById(step.parent);
            const to = step.input ? parent.getInput(step.input).connection : parent.nextConnection;
            group(() => to.connect(child.outputConnection ?? child.previousConnection));
            break;
          }
          case "unplug": group(() => block.unplug(step.heal)); break;
          case "delete": group(() => block.dispose(step.heal)); break;
          case "field": group(() => block.setFieldValue(step.value, step.name)); break;
          case "click": { const field = block.getField(step.field); field.clickHandler(field); break; }
          case "minusArg": {
            const row = block.inputList.find((i) => i.name === block.argData_[step.index].argId);
            const minus = row.fieldRow[0];
            minus.clickHandler(minus);
            break;
          }
          case "renameArg": group(() => block.setFieldValue(step.value, block.argData_[step.index].argId)); break;
          case "renameVariable": group(() => ws.renameVariableById(ws.getVariable(step.name).getId(), step.value)); break;
          case "deleteVariable": group(() => ws.deleteVariableById(ws.getVariable(step.name).getId())); break;
          case "undo": ws.undo(false); break;
          case "redo": ws.undo(true); break;
          default: throw new Error(`Unknown step ${step.op}`);
        }
        await flush();
        states.push(strip(Blockly.serialization.workspaces.save(ws)));
      }
      out.push({ ...script, states });
    } finally {
      ws.dispose();
    }
  }
  return out;
}

// ── Sample workspaces ────────────────────────────────────────────────────────────────────────

/** Gives every block of a state an id (b1, b2, …), so Blockly's output is reproducible. */
function withIds(state, counter = { n: 0 }) {
  const out = { ...state, id: state.id ?? `b${++counter.n}` };
  if (out.inputs) out.inputs = Object.fromEntries(Object.entries(out.inputs).map(([k, c]) => [k, Object.fromEntries(Object.entries(c).map(([w, b]) => [w, withIds(b, counter)]))]));
  if (out.next) out.next = Object.fromEntries(Object.entries(out.next).map(([w, b]) => [w, withIds(b, counter)]));
  return out;
}

/** Toolbox state with catalog keys → plain English text (samples are workspaces as saved). */
function plainTexts(state, t) {
  if (Array.isArray(state)) return state.map((x) => plainTexts(x, t));
  if (state && typeof state === "object") {
    if (Object.keys(state).length === 1 && typeof state.key === "string") return t(state.key);
    return Object.fromEntries(Object.entries(state).map(([k, v]) => [k, plainTexts(v, t)]));
  }
  return state;
}

/** `input` loaded into a headless workspace and saved again: what the C++ side must produce. */
function roundTrip(Blockly, input) {
  const ws = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load(input, ws);
    return Blockly.serialization.workspaces.save(ws);
  } finally {
    ws.dispose();
  }
}

function sample(Blockly, input, extra = {}) {
  return { ...extra, input, saved: roundTrip(Blockly, input) };
}

function buildSamples({ Blockly, toolbox, types, migrateWorkspaceState, fillAllShadows, t }) {
  const variables = [
    { name: "item", id: "v-item" }, { name: "i", id: "v-i" }, { name: "j", id: "v-j" }, { name: "count", id: "v-count" },
    { name: "strip", id: "v-strip", type: "NeoPixel" }, { name: "leds", id: "v-leds", type: "NeoPixel" },
    { name: "x", id: "v-x" }, { name: "y", id: "v-y" },
  ];
  const counter = { n: 0 };
  const grid = (states) => states.map((s, i) => ({ ...withIds(s, counter), x: (i % 6) * 320, y: Math.floor(i / 6) * 160 }));

  const toolboxBlocks = toolbox.categories.flatMap((c) => c.contents ?? []).map((s) => plainTexts(s, t));
  const samples = {};
  samples.toolbox = sample(Blockly, { blocks: { languageVersion: 0, blocks: grid(toolboxBlocks) }, variables });

  counter.n = 0;
  const loose = types.map((type) => ({ type }));
  samples.allTypes = sample(Blockly, { blocks: { languageVersion: 0, blocks: grid(loose) }, variables });

  counter.n = 0;
  const shapeBlocks = SHAPES.filter(([type]) => !type.startsWith("procedures_call") && type !== "procedures_ifreturn")
    .flatMap(([type, states]) => states.map((extraState) => ({ type, extraState })));
  const defs = [
    { type: "procedures_defnoreturn", fields: { NAME: "f" }, extraState: { params: [{ name: "x", id: "v-x", argId: "a-fx" }] } },
    { type: "procedures_defreturn", fields: { NAME: "g" }, extraState: { params: [{ name: "x", id: "v-x", argId: "a-gx" }, { name: "y", id: "v-y", argId: "a-gy" }] },
      inputs: { STACK: { block: { type: "procedures_ifreturn", extraState: '<mutation value="1"></mutation>' } } } },
    { type: "procedures_callnoreturn", extraState: { name: "f", params: ["x"] }, inputs: { ARG0: { shadow: { type: "math_number", fields: { NUM: 3 } } } } },
    { type: "procedures_callreturn", extraState: { name: "g", params: ["x", "y"] } },
  ];
  samples.mutations = sample(Blockly, { blocks: { languageVersion: 0, blocks: grid([...shapeBlocks.map((s) => ({ ...s, fields: shapeFields(s) })), ...defs]) }, variables });

  // Empty inputs get default shadows when the web app opens a file (src/blocks/autoShadow.ts).
  counter.n = 0;
  const filledInput = { blocks: { languageVersion: 0, blocks: grid([
    ...types.filter((type) => !type.startsWith("procedures_")).map((type) => ({ type })),
    ...shapeBlocks.map((s) => ({ ...s, fields: shapeFields(s) })),
    { type: "controls_if", extraState: { elseIfCount: 2, hasElse: true } },
    { type: "text_join", extraState: { itemCount: 5 } },
  ]) }, variables };
  const filledSpace = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load(filledInput, filledSpace);
    fillAllShadows(filledSpace);
    // The toolbox module was loaded with catalog keys for texts; the app shows English here.
    const english = (value) => JSON.parse(JSON.stringify(value, (_key, v) => (typeof v === "string" && v.startsWith("toolbox.defaults.") ? t(v) : v)));
    samples.filled = { input: filledInput, saved: english(Blockly.serialization.workspaces.save(filledSpace)) };
  } finally {
    filledSpace.dispose();
  }

  counter.n = 0;
  samples.program = sample(Blockly, { blocks: { languageVersion: 0, blocks: [withIds(PROGRAM_START, counter), withIds(PROGRAM, counter), { ...withIds(PROGRAM_FUNCTION, counter), x: 520, y: 40 }] }, variables });

  counter.n = 0;
  const legacy = { blocks: { languageVersion: 0, blocks: grid(LEGACY) }, variables: variables.filter((v) => v.type !== "NeoPixel") };
  const migrated = migrateWorkspaceState(legacy);
  samples.legacy = { input: legacy, migrated, saved: roundTrip(Blockly, migrated) };

  counter.n = 0;
  samples.comments = sample(Blockly, {
    blocks: { languageVersion: 0, blocks: [
      { ...withIds({ type: "hub_wait", icons: { comment: { text: "Wait a bit\nthen go on", pinned: true, height: 80, width: 160 } }, inputs: { SECONDS: { shadow: { type: "math_number", fields: { NUM: 2 } } } } }, counter), x: 10, y: 10 },
      { ...withIds({ type: "when_program_starts", collapsed: true, data: "custom data", inputs: { DO: { block: { type: "hub_quit", disabledReasons: ["MANUALLY_DISABLED"] } } } }, counter), x: 10, y: 200 },
      { ...withIds({ type: "math_arithmetic", inline: false, deletable: false, movable: false, editable: false, fields: { OP: "MULTIPLY" } }, counter), x: 300, y: 10 },
    ] },
    workspaceComments: [{ id: "c1", text: "A note on the workspace", x: 400, y: 300, width: 200, height: 100 }],
    variables,
  });

  return samples;
}

/** Fields that make a shape sample consistent (a block without AT input has WHERE = FIRST, …). */
function shapeFields({ type, extraState }) {
  if (typeof extraState !== "string") return undefined;
  if (/at="false"/.test(extraState) && ["lists_getIndex", "lists_setIndex", "text_charAt"].includes(type)) return { WHERE: "FIRST", ...(type === "lists_getIndex" ? { MODE: /statement="true"/.test(extraState) ? "REMOVE" : "GET" } : {}) };
  if (/at1="false"/.test(extraState) || /at2="false"/.test(extraState)) {
    return { WHERE1: /at1="false"/.test(extraState) ? "FIRST" : "FROM_START", WHERE2: /at2="false"/.test(extraState) ? "LAST" : "FROM_START" };
  }
  if (type === "lists_getIndex" && /statement="true"/.test(extraState)) return { MODE: "REMOVE" };
  if (type === "math_number_property") return { PROPERTY: "DIVISIBLE_BY" };
  if (type === "math_on_list") return { OP: /MODE/.test(extraState) ? "MODE" : "SUM" };
  if (type === "lists_split") return { MODE: /JOIN/.test(extraState) ? "JOIN" : "SPLIT" };
  if (type.startsWith("text_prompt")) return { TYPE: "NUMBER" };
  return undefined;
}

const num = (n) => ({ shadow: { type: "math_number", fields: { NUM: n } } });
const text = (s) => ({ shadow: { type: "text", fields: { TEXT: s } } });

const PROGRAM_START = {
  type: "when_program_starts", x: 40, y: 40,
  inputs: { DO: { block: { type: "variables_set", fields: { VAR: { id: "v-count" } }, inputs: { VALUE: num(0) } } } },
};

const PROGRAM = {
  type: "program_forever", x: 40, y: 160,
  inputs: { DO: { block: {
    type: "controls_if", extraState: { elseIfCount: 1, hasElse: true },
    inputs: {
      IF0: { block: { type: "hub_button_pressed", fields: { BTN: "left" } } },
      DO0: { block: { type: "hub_led_color", inputs: { COLOR: { shadow: { type: "color_literal", fields: { COLOR: "RED" } } } } } },
      IF1: { block: { type: "logic_compare", fields: { OP: "GT" }, inputs: { A: { block: { type: "variables_get", fields: { VAR: { id: "v-count" } } } }, B: num(10) } } },
      DO1: { block: { type: "motor_start_speed", fields: { PORT: "A" }, inputs: { SPEED: num(50) }, next: { block: { type: "hub_wait", inputs: { SECONDS: num(0.5) } } } } },
      ELSE: { block: { type: "math_change", fields: { VAR: { id: "v-count" } }, inputs: { DELTA: num(1) },
        next: { block: { type: "text_print", inputs: { TEXT: { shadow: { type: "text", fields: { TEXT: "count" } }, block: { type: "text_join", extraState: { itemCount: 3 }, inputs: { ADD0: text("n = "), ADD1: { block: { type: "variables_get", fields: { VAR: { id: "v-count" } } } }, ADD2: text("!") } } } } } } } },
    },
    next: { block: { type: "procedures_callnoreturn", extraState: { name: "blink", params: ["x"] }, inputs: { ARG0: num(3) } } },
  } } },
};

const PROGRAM_FUNCTION = {
  type: "procedures_defnoreturn", fields: { NAME: "blink" }, extraState: { params: [{ name: "x", id: "v-x", argId: "a-blink-x" }] },
  icons: { comment: { text: "Blinks x times", pinned: false, height: 80, width: 160 } },
  inputs: { STACK: { block: {
    type: "controls_for", fields: { VAR: { id: "v-i" } },
    inputs: {
      FROM: num(1), TO: { shadow: { type: "math_number", fields: { NUM: 10 } }, block: { type: "variables_get", fields: { VAR: { id: "v-x" } } } }, BY: num(1),
      DO: { block: {
        type: "hub_led_rgb", inputs: { R: num(255), G: num(0), B: { shadow: { type: "math_number", fields: { NUM: 0 } }, block: { type: "math_random_int", inputs: { FROM: num(0), TO: num(255) } } } },
        next: { block: { type: "hub_wait", inputs: { SECONDS: num(0.2) } } },
      } },
    },
  } } },
};

/** Blocks as older versions of the web app saved them (see src/blocks/migrate.ts). */
const LEGACY = [
  { type: "remote_get", fields: { NAME: "speed" } },
  { type: "hub_led_color", fields: { COLOR: "GREEN" } },
  { type: "neopixel_fill", inputs: { R: num(1), G: num(2), B: num(3) } },
  { type: "when_program_starts", inputs: { DO: { block: { type: "hub_led_color", fields: { COLOR: "BLUE" }, next: { block: { type: "neopixel_clear" } } } } } },
];

