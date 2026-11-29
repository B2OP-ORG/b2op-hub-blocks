// Python ↔ Blocks translation checks. Blockly (and the translator, which
// derives its patterns from the block generators) is loaded lazily so it
// stays out of the main bundle.

import { newBlocksProject, stripBlocksHeader } from "../project/format";
import { normalizePython } from "./pythonToBlocks/helpers";
import { type Stmt, dump } from "./pythonToBlocks/ast";
import { parsePython } from "./pythonToBlocks/parser";

export function emptyWorkspace(): unknown {
  return newBlocksProject().workspace;
}

/** Generate Python for a workspace JSON using a headless Blockly workspace. */
export async function pythonFromWorkspace(workspace: unknown): Promise<string> {
  const { generate } = await import("./pythonToBlocks");
  return generate(workspace);
}

export interface TranslationCheck {
  /** Some code only maps to raw-Python blocks. */
  hasRaw: boolean;
  /** Python regenerated from the translated blocks equals the source. */
  roundTripOk: boolean;
  workspace: unknown;
  regen: string;
}

/** Translate Python (header ignored) to blocks and check it round-trips. */
export async function checkTranslation(source: string): Promise<TranslationCheck> {
  const { generate, isBoilerplate, workspaceFromPython } = await import("./pythonToBlocks");
  const body = stripBlocksHeader(source);
  const { workspace, hasRaw } = workspaceFromPython(body);
  const regen = generate(workspace);
  return { hasRaw, roundTripOk: sameProgram(regen, body, isBoilerplate), workspace, regen };
}

/**
 * `a` (generated) is the same program as `b`: equal text, or equal
 * structure — parentheses, quoting, spacing and import order don't count;
 * comments (wherever they sit) do. `a` may declare more variables
 * (Blockly's `x = None`), but must keep every declaration of `b`.
 */
export function samePython(a: string, b: string): boolean {
  const na = normalizePython(stripBlocksHeader(a));
  const nb = normalizePython(stripBlocksHeader(b));
  if (na === nb) return true;
  const sa = structure(na);
  const sb = structure(nb);
  return sa.key === sb.key && [...sb.decls].every((d) => sa.decls.has(d));
}

/**
 * `regen` does what `source` does: like samePython, but `regen` may also
 * import more and contain generator boilerplate (`isBoilerplate`) the source
 * lacks.
 */
export function sameProgram(regen: string, source: string, isBoilerplate: (s: Stmt, src: string) => boolean): boolean {
  if (samePython(regen, source)) return true;
  const src = parsePython(normalizePython(stripBlocksHeader(source)));
  const srcKeys = new Set(src.body.map((s) => dump(s, src.source)));
  const srcImports = importSet(src.body);
  const r = normalizePython(stripBlocksHeader(regen));
  const rm = parsePython(r);
  const keep = rm.body.filter((s) => s.kind === "Import" || s.kind === "ImportFrom" || !(isBoilerplate(s, rm.source) && !srcKeys.has(dump(s, rm.source))));
  const extraImports = [...importSet(rm.body)].filter((k) => !srcImports.has(k));
  const sa = structure(r, keep, new Set(extraImports));
  const sb = structure(src.source);
  return sa.key === sb.key && [...sb.decls].every((d) => sa.decls.has(d));
}

function importSet(body: Stmt[]): Set<string> {
  const out = new Set<string>();
  for (const s of body) {
    if (s.kind === "Import" || s.kind === "ImportFrom") {
      for (const a of s.names) out.add(s.kind === "Import" ? `import ${a.name} as ${a.asname ?? a.name}` : `from ${s.module} import ${a.name} as ${a.asname ?? a.name}`);
    }
  }
  return out;
}

function structure(src: string, only?: Stmt[], ignoreImports?: Set<string>): { key: string; decls: Set<string> } {
  const mod = parsePython(src);
  if (only) mod.body = only;
  const imports = new Set<string>();
  const comments: string[] = [];
  const body: Stmt[] = [];
  const declared = new Set<string>();
  let decls = true;
  for (const s of mod.body) {
    if (s.kind === "Import" || s.kind === "ImportFrom") {
      for (const a of s.names) {
        const key = s.kind === "Import" ? `import ${a.name} as ${a.asname ?? a.name}` : `from ${s.module} import ${a.name} as ${a.asname ?? a.name}`;
        if (!ignoreImports?.has(key)) imports.add(key);
      }
      comments.push(...s.comments);
      if (s.trailing !== undefined) comments.push(s.trailing);
      continue;
    }
    const isDecl = s.kind === "Assign" && s.targets.length === 1 && s.targets[0].kind === "Name" && s.value.kind === "Const" &&
      s.value.value === "None" && !s.comments.length && s.trailing === undefined;
    if (decls && isDecl) {
      declared.add((s.targets[0] as { id: string }).id);
      continue;
    }
    if (s.kind !== "Comment") decls = false;
    body.push(s);
  }
  const walk = (stmts: Stmt[]) => {
    for (const s of stmts) {
      comments.push(...s.comments);
      if (s.trailing !== undefined) comments.push(s.trailing);
      if (s.kind === "If" || s.kind === "While" || s.kind === "For") { walk(s.body); walk(s.orelse); }
      else if (s.kind === "FunctionDef") walk(s.body);
    }
  };
  walk(body);
  return {
    key: `${[...imports].sort().join("\n")}\n${dump(body.filter((s) => s.kind !== "Comment"), mod.source)}\n${comments.sort().join("\n")}`,
    decls: declared,
  };
}
