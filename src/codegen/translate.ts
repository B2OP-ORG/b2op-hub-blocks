// Python ↔ Blocks translation checks. Blockly (and the translator, which
// derives its patterns from the block generators) is loaded lazily so it
// stays out of the main bundle.

import { newBlocksProject, stripBlocksHeader } from "../project/format";
import { normalizePython } from "./pythonToBlocks/helpers";
import { type Expr, type Stmt, dump } from "./pythonToBlocks/ast";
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
  // Top-level functions (and scene handler registrations) may sit anywhere:
  // the generator puts handlers before the main code and procedures in the
  // preamble.
  const defs: string[] = [];
  const defNames = new Set(mod.body.flatMap((s) => (s.kind === "FunctionDef" ? [s.name] : [])));
  let decls = true;
  for (const s of mod.body) {
    if (s.kind === "FunctionDef") {
      defs.push(functionKey(s, mod.source));
      collectComments([s], comments);
      continue;
    }
    if (isHandlerRegistration(s, defNames)) {
      defs.push(dump(s, mod.source));
      collectComments([s], comments);
      continue;
    }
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
  collectComments(body, comments);
  return {
    key: `${[...imports].sort().join("\n")}\n${defs.sort().join("\n")}\n${dump(body.filter((s) => s.kind !== "Comment"), mod.source)}\n${comments.sort().join("\n")}`,
    decls: declared,
  };
}

function collectComments(stmts: Stmt[], out: string[]): void {
  for (const s of stmts) {
    out.push(...s.comments);
    if (s.trailing !== undefined) out.push(s.trailing);
    if (s.kind === "If" || s.kind === "While" || s.kind === "For") { collectComments(s.body, out); collectComments(s.orelse, out); }
    else if (s.kind === "FunctionDef") collectComments(s.body, out);
  }
}

/** `module.on("widget", handler)` for a top-level function. */
function isHandlerRegistration(s: Stmt, defNames: Set<string>): boolean {
  if (s.kind !== "Expr" || s.value.kind !== "Call") return false;
  const c = s.value;
  return c.func.kind === "Attribute" && c.func.attr === "on" && c.args.length === 2 &&
    c.args[0].kind === "Str" && c.args[1].kind === "Name" && defNames.has(c.args[1].id);
}

/**
 * A function's structure. `global` statements don't count where they sit,
 * nor for names the function never assigns (they change nothing): only the
 * set of declared names it assigns does.
 */
function functionKey(def: Stmt & { kind: "FunctionDef" }, source: string): string {
  const declared = new Set<string>();
  const assigned = new Set<string>();
  const addTarget = (e: Expr) => {
    if (e.kind === "Name") assigned.add(e.id);
    else if (e.kind === "Tuple" || e.kind === "List") e.elts.forEach(addTarget);
  };
  const strip = (stmts: Stmt[]): Stmt[] =>
    stmts.flatMap((s): Stmt[] => {
      switch (s.kind) {
        case "Global": s.names.forEach((n) => declared.add(n)); return [];
        case "Assign": s.targets.forEach(addTarget); return [s];
        case "AugAssign": addTarget(s.target); return [s];
        case "For": addTarget(s.target); return [{ ...s, body: strip(s.body), orelse: strip(s.orelse) }];
        case "If": case "While": return [{ ...s, body: strip(s.body), orelse: strip(s.orelse) }];
        case "Raw":
          // Names in verbatim code may be assigned there.
          for (const m of source.slice(s.start, s.end).matchAll(/[A-Za-z_]\w*/g)) assigned.add(m[0]);
          return [s];
        default: return [s];
      }
    });
  const body = strip(def.body).filter((s) => s.kind !== "Comment");
  const needed = [...declared].filter((n) => assigned.has(n)).sort();
  return `${dump({ ...def, body }, source)}|global:${needed.join(",")}`;
}
