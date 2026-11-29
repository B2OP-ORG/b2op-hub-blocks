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

/** Remove every marker line (markers outside a loop do nothing). */
export function stripNoScreenUpdate(code: string): string {
  return code.split("\n").filter((l) => !isMarker(l)).join("\n");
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
