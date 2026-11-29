/**
 * Blocks that emit user-supplied Python verbatim. Used as the best-effort
 * carrier when converting a Python project back to Blocks — the source text
 * is reproduced 1:1 by the generator.
 */
export const RAW_BLOCKS = [
  {
    // Statements; the source text is stored on `block.data`.
    type: "raw_python",
    message0: "raw Python code",
    previousStatement: null,
    nextStatement: null,
    colour: 290,
    tooltip: "Verbatim Python. Populated when converting a Python project to Blocks; edit the source in Python mode.",
  },
  {
    // One expression (shown on the block), for values no block can express.
    type: "raw_python_expr",
    message0: "%1",
    args0: [{ type: "field_label_serializable", name: "CODE", text: "0" }],
    output: null,
    colour: 290,
    tooltip: "Verbatim Python value. Populated when converting a Python project to Blocks; edit the source in Python mode.",
  },
  {
    // One import statement, hoisted to the top of the program with the others.
    type: "python_import",
    message0: "%1",
    args0: [{ type: "field_input", name: "CODE", text: "import math" }],
    previousStatement: null,
    nextStatement: null,
    colour: 290,
    tooltip: "A Python import (e.g. `import math` or `from machine import Pin`). Goes to the top of the program.",
  },
] as const;
