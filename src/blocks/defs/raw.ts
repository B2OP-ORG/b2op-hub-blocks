/**
 * Blocks that emit user-supplied Python verbatim. Used as the best-effort
 * carrier when converting a Python project back to Blocks — the source text
 * is reproduced 1:1 by the generator.
 */
export const RAW_BLOCKS = [
  {
    // Statements; the source text is stored on `block.data`.
    type: "raw_python",
    previousStatement: null,
    nextStatement: null,
    colour: 290,
  },
  {
    // One expression (shown on the block), for values no block can express.
    type: "raw_python_expr",
    args0: [{ type: "field_label_serializable", name: "CODE", text: "0" }],
    output: null,
    colour: 290,
  },
  {
    // One import statement, hoisted to the top of the program with the others.
    type: "python_import",
    args0: [{ type: "field_input", name: "CODE", text: "import math" }], // i18n-ignore: Python code
    previousStatement: null,
    nextStatement: null,
    colour: 290,
  },
] as const;
