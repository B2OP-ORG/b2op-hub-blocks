import type { PythonGenerator } from "blockly/python";
import { isLvglUsed } from "../setup";

const LOOP_BLOCKS = [
  "controls_whileUntil",
  "controls_repeat",
  "controls_repeat_ext",
  "controls_for",
  "controls_forEach",
];

/**
 * Line emitted by the `don't update screen in this loop` block. The loop that
 * directly contains it drops it and skips the automatic `lv.timer_handler()`;
 * workspaceToPython strips any left outside a loop.
 */
export const NO_SCREEN_UPDATE = "#@b2op:no-screen-update";

const isMarker = (l: string) => l.trim() === NO_SCREEN_UPDATE;

const indentOf = (l: string) => l.length - l.trimStart().length;

/**
 * Remove every marker line (markers outside a loop do nothing). A marker that
 * is the only statement of its block (an `if` branch, a function) becomes
 * `pass`, so the block stays valid Python.
 */
export function stripNoScreenUpdate(code: string): string {
  const lines = code.split("\n");
  const out: string[] = [];
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (!isMarker(line)) {
      out.push(line);
      continue;
    }
    const indent = indentOf(line);
    // The line that opens the block (comments of the marker block come between).
    const opener = [...out].reverse().find((l) => l.trim() !== "" && !l.trim().startsWith("#"));
    const opens = !!opener && opener.trimEnd().endsWith(":") && indentOf(opener) < indent;
    const passed = !!opener && opener.trim() === "pass" && indentOf(opener) === indent;
    const next = lines.slice(i + 1).find((l) => l.trim() !== "" && !isMarker(l));
    if (opens && !passed && (!next || indentOf(next) < indent)) out.push(line.slice(0, indent) + "pass");
  }
  return out.join("\n");
}

/**
 * Finish a loop body (lines at `indent`, deeper lines belong to nested blocks):
 * drop the marker and Blockly's stray `pass`, and append `lv.timer_handler()`
 * when the program uses LVGL, the body has no top-level call yet and the
 * marker isn't there. Returns the new body lines (never empty).
 */
export function finishLoopBody(body: string[], indent: string, gen: PythonGenerator): string[] {
  const isTopLevel = (l: string) => l.startsWith(indent) && !l.startsWith(indent + indent);
  const suppressed = body.some((l) => isTopLevel(l) && isMarker(l));
  const hasUpdate = body.some((l) => isTopLevel(l) && l.includes("lv.timer_handler()"));
  const out = body.filter((l) => !(isTopLevel(l) && (isMarker(l) || l.trim() === "pass")));
  if (!suppressed && !hasUpdate && isLvglUsed(gen)) out.push(`${indent}lv.timer_handler()`);
  if (!out.some((l) => l.trim() !== "")) out.push(`${indent}pass`);
  return out;
}

/**
 * When LVGL is in use, append `lv.timer_handler()` to every loop body that
 * doesn't already contain one (and has no `don't update screen` block).
 */
export function registerLoopSleepOverrides(gen: PythonGenerator): void {
  for (const type of LOOP_BLOCKS) {
    const orig = gen.forBlock[type];
    if (!orig) continue;
    gen.forBlock[type] = function (block, generator) {
      const g = generator ?? gen;
      const result = orig.call(this, block, g);
      const code = Array.isArray(result) ? result[0] : result;
      if (typeof code !== "string" || !code) return result;

      const indent = g.INDENT;
      const lines = code.replace(/\n+$/, "").split("\n");
      const bodyStart = lines.findIndex((l) => l.startsWith(indent));
      if (bodyStart < 0) return result;

      const header = lines.slice(0, bodyStart);
      const body = finishLoopBody(lines.slice(bodyStart), indent, g);
      return [...header, ...body].join("\n") + "\n";
    };
  }
}
