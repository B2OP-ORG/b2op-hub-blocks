import type { Block } from "blockly";
import { Order, type PythonGenerator } from "blockly/python";

/** `import a[ as b][, ...]` or `from m import ...`. */
export const IMPORT_RE = /^(?:import\s+[\w.]+(?:\s+as\s+\w+)?(?:\s*,\s*[\w.]+(?:\s+as\s+\w+)?)*|from\s+\.*[\w.]*\s+import\s+.+)$/;

/**
 * Precedence of a verbatim expression, so the generator parenthesizes it
 * only where needed: atoms, calls, attributes and subscripts bind tightest;
 * anything with a top-level operator or keyword gets Order.NONE (wrapped
 * whenever it sits inside another operator).
 */
export function rawExprOrder(code: string): number {
  let depth = 0;
  let quote: string | null = null;
  for (let i = 0; i < code.length; i++) {
    const c = code[i];
    if (quote) {
      if (c === "\\") i++;
      else if (c === quote) quote = null;
      continue;
    }
    if (c === "'" || c === '"') quote = c;
    else if ("([{".includes(c)) depth++;
    else if (")]}".includes(c)) depth--;
    else if (depth === 0) {
      if (/\s/.test(c) || "+-*/%<>=!&|^~@:,".includes(c)) {
        // A leading minus on a number literal is still one atom.
        if (c === "-" && i === 0 && /^-\d[\d.]*$/.test(code)) return Order.UNARY_SIGN;
        return Order.NONE;
      }
    }
  }
  return Order.ATOMIC;
}

export function registerRawGenerators(gen: PythonGenerator): void {
  gen.forBlock["raw_python"] = (block: Block) => {
    const code = (block.data as string | undefined) ?? "";
    if (!code) return "";
    return code.endsWith("\n") ? code : code + "\n";
  };

  gen.forBlock["raw_python_expr"] = (block: Block) => {
    const code = String(block.getFieldValue("CODE") ?? "").trim() || "None";
    return [code, rawExprOrder(code)];
  };

  gen.forBlock["python_import"] = (block: Block) => {
    const line = String(block.getFieldValue("CODE") ?? "").trim().replace(/\s+/g, " ");
    if (IMPORT_RE.test(line)) {
      (gen as unknown as { definitions_: Record<string, string> }).definitions_[`import_block:${line}`] = line;
    }
    return "";
  };
}
