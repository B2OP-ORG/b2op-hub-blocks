import type { Block, Workspace } from "blockly";
import { pythonGenerator } from "blockly/python";
import { registerAllBlocks } from "../blocks";
import { DEVICE_VAR_NAMES, needsTime } from "../blocks/setup";
import { finishLoopBody, stripNoScreenUpdate } from "../blocks/generators/loops";
import { resetRemoteGen } from "../blocks/generators/remote";
import { resetLvglGen } from "../blocks/generators/lvgl";
import { eventParams, needsScene } from "../blocks/generators/scene";
import { splitWidgetRef } from "../blocks/defs/scene";
import { findSceneWidget, sceneList } from "../scene/registry";

registerAllBlocks();
// Device handles are module-level names: keep user variables from shadowing them.
pythonGenerator.addReservedWords(DEVICE_VAR_NAMES.join(","));
// Block comments are emitted as-is (Python → Blocks keeps source comments on blocks).
pythonGenerator.COMMENT_WRAP = 10000;

const DEFS_SEPARATOR = "\n\n\n";
/** Scene module names already added to the generator's reserved words (it only appends). */
const reservedModules = new Set<string>();
const PROGRAM_HAT = "when_program_starts";
const FOREVER_HAT = "program_forever";
/** Blocks that pause: a `repeat forever` ending in one gets no extra pause. */
const DELAY_BLOCKS = new Set(["hub_wait"]);
/** Blocks that emit no statement of their own (ignored when finding the last block). */
const MARKER_BLOCKS = new Set(["lvgl_no_screen_update"]);
/** Pause added after every round of `repeat forever` (lets the hub handle buttons / stop). */
const FOREVER_PAUSE = "time.sleep_ms(10)";
const BUTTON_HAT = "on_button_pressed";
const SCENE_HAT = "scene_on_event";
const VALID_BUTTONS = new Set(["center", "up", "down", "left", "right"]);
const PROC_TYPES = new Set(["procedures_defnoreturn", "procedures_defreturn"]);


function indentBody(text: string): string {
  const t = text.replace(/\s+$/, "");
  if (!t) return "    pass";
  return t
    .split("\n")
    .map((l) => (l.length ? "    " + l : l))
    .join("\n");
}

/** Last enabled statement block of the chain starting at `first` (markers skipped). */
function lastStatement(first: Block): Block | null {
  let last: Block | null = null;
  for (let b: Block | null = first; b; b = b.getNextBlock()) {
    if (b.isEnabled() && !MARKER_BLOCKS.has(b.type)) last = b;
  }
  return last;
}

/**
 * Emit Python for a workspace. All blocks chained under `when_program_starts`
 * become top-level statements; `repeat forever` bodies follow as one
 * `while True:` loop (screen update + 10 ms pause added, see below). Button hats become `@hub.buttons.on()` decorated
 * functions, emitted before the main body. Procedure defs become top-level `def`s
 * via Blockly's normal definitions_ machinery. Orphan blocks are ignored.
 * An empty workspace gives "".
 */
export function workspaceToPython(workspace: Workspace): string {
  resetRemoteGen();
  resetLvglGen();
  const gen = pythonGenerator;
  // Scene modules are imported by name: keep user variables from shadowing them.
  const newModules = sceneList().map((s) => s.module.split(".")[0]).filter((m) => !reservedModules.has(m));
  if (newModules.length) {
    for (const m of newModules) reservedModules.add(m);
    gen.addReservedWords(newModules.join(","));
  }
  gen.init(workspace);

  for (const top of workspace.getTopBlocks(true)) {
    if (PROC_TYPES.has(top.type)) gen.blockToCode(top);
  }

  const allVarNames = workspace.getVariableMap().getAllVariables().map((v) => gen.getVariableName(v.getId()));
  const globalDecl = allVarNames.length ? `global ${allVarNames.join(", ")}\n` : "";

  const mainBodies: string[] = [];
  const buttonDefs: string[] = [];
  const buttonCounts: Record<string, number> = {};
  const handlerNames = new Set<string>();
  const foreverChildren: Block[] = [];
  let hasForever = false;

  for (const top of workspace.getTopBlocks(true)) {
    if (top.type === PROGRAM_HAT) {
      const child: Block | null = top.getInputTargetBlock("DO");
      if (child) {
        const code = gen.blockToCode(child);
        const text = Array.isArray(code) ? code[0] : code;
        if (text) mainBodies.push(text);
      }
    } else if (top.type === FOREVER_HAT) {
      // Generated after everything else, once it's known whether LVGL is used.
      const child: Block | null = top.getInputTargetBlock("DO");
      if (child) foreverChildren.push(child);
      hasForever = true;
    } else if (top.type === BUTTON_HAT) {
      const btn = top.getFieldValue("BTN");
      if (!VALID_BUTTONS.has(btn)) continue;
      const child: Block | null = top.getInputTargetBlock("DO");
      const code = child ? gen.blockToCode(child) : "";
      const body = Array.isArray(code) ? code[0] : code;
      const n = (buttonCounts[btn] = (buttonCounts[btn] ?? 0) + 1);
      const suffix = n === 1 ? "" : `_${n}`;
      const name = `_on_btn_${btn}${suffix}`;
      buttonDefs.push(`@hub.buttons.on("${btn}")\ndef ${name}():\n${indentBody(globalDecl + body)}`);
    } else if (top.type === SCENE_HAT) {
      const [module, widget] = splitWidgetRef(top.getFieldValue("WIDGET") ?? "");
      // Deleted / not yet created widget: no handler at all.
      const kind = module && widget ? findSceneWidget(module, widget)?.kind : undefined;
      if (!kind) continue;
      needsScene(gen, module);
      const child: Block | null = top.getInputTargetBlock("DO");
      const code = child ? gen.blockToCode(child) : "";
      const body = Array.isArray(code) ? code[0] : code;
      const { params, prelude } = eventParams(kind, body);
      const base = `_on_${module.split(".").join("_")}_${widget}`;
      let name = base;
      for (let n = 2; handlerNames.has(name); n++) name = `${base}_${n}`;
      handlerNames.add(name);
      buttonDefs.push(`def ${name}(${params}):\n${indentBody(globalDecl + prelude + body)}\n\n\n${module}.on("${widget}", ${name})`);
    }
  }

  if (Object.keys(buttonCounts).length) {
    (gen as unknown as { definitions_: Record<string, string> }).definitions_["hub_lpf2_import"] = "import hub, lpf2";
  }

  const foreverCode = hasForever ? foreverLoop(foreverChildren) : "";

  const emitParts: string[] = [];
  for (const def of buttonDefs) emitParts.push(def);
  const main = [...mainBodies, foreverCode].join("").replace(/\s+$/, "");
  if (main) emitParts.push(main);

  const body = stripNoScreenUpdate(emitParts.join("\n\n\n")).replace(/\s+$/, "");
  const combined = gen.finish("");
  (gen as unknown as { definitions_: Record<string, string> }).definitions_ = {};

  const sepIdx = combined.indexOf(DEFS_SEPARATOR);
  const preamble = sepIdx >= 0 ? combined.slice(0, sepIdx) : combined.trimEnd();

  const parts: string[] = [];
  if (preamble) parts.push(preamble);
  if (body) parts.push(body);
  if (!parts.length) return "";
  return postProcess(parts.join("\n\n")) + "\n";
}

/** MicroPython has no `numbers` module: Blockly's `Number` checks become `(int, float)`. */
export function postProcess(code: string): string {
  return code
    .replace(/^from numbers import Number\n?/gm, "")
    .replace(/isinstance\(([^,]+),\s*Number\)/g, "isinstance($1, (int, float))");
}

/**
 * `while True:` for the `repeat forever` bodies (in workspace order). Like any
 * loop it calls `lv.timer_handler()` at the end when LVGL is used (unless a
 * `don't update screen` block sits directly in it), then pauses 10 ms unless
 * the last block already waits.
 */
function foreverLoop(children: Block[]): string {
  const gen = pythonGenerator;
  const indent = gen.INDENT;
  let last: Block | null = null;
  let text = "";
  for (const child of children) {
    const code = gen.blockToCode(child);
    text += Array.isArray(code) ? code[0] : code;
    last = lastStatement(child) ?? last;
  }
  const trimmed = text.replace(/\s+$/, "");
  const lines = trimmed ? trimmed.split("\n") : [];
  let body = finishLoopBody(lines.map((l) => (l.length ? indent + l : l)), indent, gen);
  if (!last || !DELAY_BLOCKS.has(last.type)) {
    needsTime(gen);
    body = body.filter((l) => l !== `${indent}pass`);
    body.push(`${indent}${FOREVER_PAUSE}`);
  }
  return `while True:\n${body.join("\n")}\n`;
}
