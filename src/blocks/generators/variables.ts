import type { Block } from "blockly";
import { Order, type PythonGenerator } from "blockly/python";

/** Marker on `set` blocks made from `x += v` (Python → Blocks keeps the spelling). */
export const AUG_ASSIGN = "aug";

const AUG_OPS: Record<string, string> = { ADD: "+", MINUS: "-", MULTIPLY: "*", DIVIDE: "/", POWER: "**" };

/**
 * `set x to (x op v)` from an augmented assignment is written back as
 * `x op= v`, as long as the blocks still have that shape.
 */
export function registerVariableGenerators(gen: PythonGenerator): void {
  const orig = gen.forBlock["variables_set"];
  gen.forBlock["variables_set"] = function (block: Block, g) {
    if (block.data === AUG_ASSIGN) {
      const id = block.getFieldValue("VAR");
      const value = block.getInputTargetBlock("VALUE");
      const self = (b: Block | null) => b?.type === "variables_get" && b.getFieldValue("VAR") === id;
      let op: string | undefined;
      let rhs = "";
      if (value?.type === "math_arithmetic" && self(value.getInputTargetBlock("A"))) {
        op = AUG_OPS[value.getFieldValue("OP")];
        rhs = gen.valueToCode(value, "B", Order.NONE);
      } else if (value?.type === "math_modulo" && self(value.getInputTargetBlock("DIVIDEND"))) {
        op = "%";
        rhs = gen.valueToCode(value, "DIVISOR", Order.NONE);
      }
      if (op && rhs) return `${gen.getVariableName(id)} ${op}= ${rhs}\n`;
    }
    return orig.call(this, block, g);
  };
}
