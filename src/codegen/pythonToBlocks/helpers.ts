import type { BlockSpec } from "./types";

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/** Every block in a chain: nested inputs (blocks and shadows) and following blocks. */
export function* walkSpecs(spec: BlockSpec | undefined): Generator<BlockSpec> {
  for (let b = spec; b; b = b.next?.block) {
    yield b;
    for (const input of Object.values(b.inputs ?? {})) {
      if (input.block) yield* walkSpecs(input.block);
      if (input.shadow) yield* walkSpecs(input.shadow);
    }
  }
}

/** Some code is kept in raw-Python blocks (statement or value). */
export function hasRawBlock(chainSpec: BlockSpec | undefined): boolean {
  for (const b of walkSpecs(chainSpec)) if (b.type === "raw_python" || b.type === "raw_python_expr") return true;
  return false;
}

/** Version tag older editors wrote at the top of generated Python. */
export const LEGACY_VERSION_TAG = /^#\s*b2op-hub-blocks\s+v\d/;

export function normalizePython(src: string): string {
  return src
    .replace(/\r\n?/g, "\n")
    .split("\n")
    .filter((l) => !LEGACY_VERSION_TAG.test(l))
    .map((l) => l.replace(/\s+$/, ""))
    .join("\n")
    .replace(/\n{3,}/g, "\n\n")
    .trim();
}

export function chain(specs: BlockSpec[]): BlockSpec | undefined {
  if (specs.length === 0) return undefined;
  for (let i = specs.length - 1; i > 0; i--) {
    specs[i - 1].next = { block: specs[i] };
  }
  return specs[0];
}
