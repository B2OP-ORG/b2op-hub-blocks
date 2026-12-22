import * as Blockly from "blockly/core";
import { stripBlocksHeader } from "../../project/format";
import { migrateWorkspaceState } from "../../blocks/migrate";
import { workspaceToPython } from "../pythonGen";
import { type Stmt, stmtText } from "./ast";
import { LEGACY_VERSION_TAG, chain, walkSpecs } from "./helpers";
import { parsePython } from "./parser";
import { dump } from "./ast";
import { getTemplates } from "./templates";
import { type ModuleTranslation, endsChain, translateModule } from "./translate";
import type { BlockSpec, Translation } from "./types";

/**
 * Python → Blockly translator, used when switching a Python file to Blocks
 * mode. The source is parsed into an AST; statements and expressions are
 * matched against patterns derived from the block generators themselves
 * (templates.ts), while control flow, hats, procedures, literals and
 * variables are built directly. Anything without a block equivalent stays
 * verbatim in a raw block (statements) or raw value block (expressions),
 * imports become import blocks, so the program keeps working.
 */

export { hasRawBlock, normalizePython } from "./helpers";
export type { BlockSpec, ButtonHat, NetHat, SceneHat, Translation } from "./types";

export function pythonToBlocks(source: string): Translation {
  // The version tag older editors wrote is metadata, not a comment to keep.
  const body = stripBlocksHeader(source).split("\n").map((l) => (LEGACY_VERSION_TAG.test(l) ? "" : l)).join("\n");
  const t = translateModule(parsePython(body));
  const first = assemble(t);
  // Imports and generator-made definitions were left out: put back the ones
  // the blocks don't regenerate themselves.
  const regen = parsePython(generate(translationToWorkspace(first)));
  const bindings = new Set<string>();
  const stmts = new Set<string>();
  for (const s of regen.body) {
    if (s.kind === "Import") for (const a of s.names) bindings.add(importKey(a.name, a.asname));
    else if (s.kind === "ImportFrom") for (const a of s.names) bindings.add(fromKey(s.module, a.name, a.asname));
    else stmts.add(dump(s, regen.source));
  }
  const top: BlockSpec[] = [];
  const raws: string[] = [];
  const rawText = [...allSpecs(first)].map(rawCode).filter(Boolean).join("\n");
  const usedRaw = (name: string) => new RegExp(`(^|[^\\w.])${name}\\b`).test(rawText);
  // An alias import (`import time as t`, `from time import sleep`) is
  // redundant once the blocks import the module itself and no raw code uses it.
  const redundant = (module: string, bound: string, alias: boolean) =>
    alias && bindings.has(importKey(module, null)) && !usedRaw(bound);
  for (const s of t.preamble) {
    if (s.kind === "Import") {
      const keep = s.names.filter((a) => !bindings.has(importKey(a.name, a.asname)) && !redundant(a.name, a.asname ?? a.name, !!a.asname));
      if (keep.length) top.push(importBlock(`import ${keep.map((a) => (a.asname ? `${a.name} as ${a.asname}` : a.name)).join(", ")}`));
    } else if (s.kind === "ImportFrom") {
      const keep = s.names.filter((a) => !bindings.has(fromKey(s.module, a.name, a.asname)) && !redundant(s.module, a.asname ?? a.name, a.name !== "*"));
      if (keep.length) top.push(importBlock(`from ${s.module} import ${keep.map((a) => (a.asname ? `${a.name} as ${a.asname}` : a.name)).join(", ")}`));
    } else if (!stmts.has(dump(s, t.ctx.src))) raws.push(stmtText(t.ctx.src, s));
  }
  // Device aliases raw code still refers to.
  const rawAll = rawText + "\n" + raws.join("\n");
  for (const [name, aliasStmts] of t.aliasStmts) {
    if (new RegExp(`\\b${name}\\b`).test(rawAll)) raws.push(...aliasStmts.map((s: Stmt) => stmtText(t.ctx.src, s)));
  }
  if (raws.length) top.push({ type: "raw_python", data: raws.join("\n") });
  if (top.length) first.main = chain(first.main ? [...top, first.main] : top);
  // Loops without a screen update while the blocks use LVGL: the generator
  // would add one, so mark them `don't update screen`.
  if (bindings.has(importKey("lvgl", "lv"))) {
    for (const fix of t.ctx.loopFixes) {
      if (fix.hasUpdate) continue;
      const marker: BlockSpec = { type: "lvgl_no_screen_update" };
      const head = fix.spec.inputs?.[fix.input]?.block;
      if (!head) fix.spec.inputs = { ...fix.spec.inputs, [fix.input]: { block: marker } };
      else {
        let last = head;
        while (last.next) last = last.next.block;
        if (endsChain(last, t.ctx)) {
          // Nothing may follow `break`: the marker goes first (where it sits in the loop doesn't matter).
          marker.next = { block: head };
          fix.spec.inputs![fix.input] = { block: marker };
        } else last.next = { block: marker };
      }
    }
  }
  return assemble(t, first.main);
}

function importKey(name: string, asname: string | null): string {
  return `import ${name} as ${asname ?? name.split(".")[0]}`;
}

function fromKey(module: string, name: string, asname: string | null): string {
  return `from ${module} import ${name} as ${asname ?? name}`;
}

function importBlock(line: string): BlockSpec {
  return { type: "python_import", fields: { CODE: line } };
}

function rawCode(b: BlockSpec): string {
  if (b.type === "raw_python") return b.data ?? "";
  if (b.type === "raw_python_expr") return String(b.fields?.CODE ?? "");
  return "";
}

function assemble(t: ModuleTranslation, main = t.main): Translation {
  const foreverChain = t.foreverHat?.inputs?.DO?.block;
  return {
    main,
    forever: t.foreverHat ? { chain: foreverChain } : undefined,
    buttonHats: t.buttonHats,
    sceneHats: t.sceneHats,
    netHats: t.netHats,
    procedures: t.procedures,
    variables: [...t.ctx.vars].map((name) => {
      const type = t.ctx.varTypes.get(name);
      return type ? { name, id: name, type } : { name, id: name };
    }),
  };
}

function* allSpecs(t: Translation): Generator<BlockSpec> {
  yield* walkSpecs(t.main);
  yield* walkSpecs(t.forever?.chain);
  for (const h of t.buttonHats) yield* walkSpecs(h.chain);
  for (const h of t.sceneHats) yield* walkSpecs(h.chain);
  for (const h of t.netHats) yield* walkSpecs(h.chain);
  for (const p of t.procedures) yield* walkSpecs(p);
}

/** Some code only maps to raw-Python blocks. */
export function translationHasRaw(t: Translation): boolean {
  for (const b of allSpecs(t)) if (b.type === "raw_python" || b.type === "raw_python_expr") return true;
  return false;
}

/** Blockly workspace JSON for a translation. */
export function translationToWorkspace(t: Translation): Record<string, unknown> {
  const topBlocks: Record<string, unknown>[] = [];
  const hat = (type: string, x: number, y: number, c: BlockSpec | undefined, extra: Record<string, unknown> = {}) => {
    const b: Record<string, unknown> = { type, x, y, ...extra };
    if (c) b.inputs = { DO: { block: c } };
    topBlocks.push(b);
  };
  hat("when_program_starts", 40, 40, t.main);
  let y = 40 + 80 + blockCount(t.main) * 40;
  if (t.forever) hat("program_forever", 40, y, t.forever.chain);
  y = 40;
  for (const h of t.buttonHats) {
    hat("on_button_pressed", 420, y, h.chain, { fields: { BTN: h.btn }, ...(h.data ? { data: h.data } : {}) });
    y += 80 + blockCount(h.chain) * 40;
  }
  for (const h of t.sceneHats) {
    hat("scene_on_event", 420, y, h.chain, { fields: { WIDGET: h.widget }, ...(h.data ? { data: h.data } : {}) });
    y += 80 + blockCount(h.chain) * 40;
  }
  for (const h of t.netHats) {
    hat("net_on_message", 420, y, h.chain, { fields: { NAME: h.msg }, ...(h.data ? { data: h.data } : {}) });
    y += 80 + blockCount(h.chain) * 40;
  }
  y = 40;
  for (const p of t.procedures) {
    topBlocks.push({ ...p, x: 800, y });
    y += 80 + blockCount(p.inputs?.STACK?.block) * 40;
  }
  const workspace: Record<string, unknown> = { blocks: { languageVersion: 0, blocks: topBlocks } };
  if (t.variables.length) workspace.variables = t.variables;
  return workspace;
}

/** Statement blocks in a chain, nested bodies included (for rough layout). */
function blockCount(b: BlockSpec | undefined): number {
  let n = 0;
  for (let cur = b; cur; cur = cur.next?.block) {
    n++;
    for (const [name, input] of Object.entries(cur.inputs ?? {})) {
      if (/^(DO\d*|ELSE|STACK)$/.test(name)) n += blockCount(input.block) + 1;
    }
  }
  return n;
}

/** Python for workspace JSON (headless Blockly workspace). */
export function generate(state: unknown): string {
  const ws = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load(migrateWorkspaceState(state) as object, ws);
    return workspaceToPython(ws);
  } finally {
    ws.dispose();
  }
}

/** Translate Python (header ignored) to workspace JSON. */
export function workspaceFromPython(source: string): { workspace: Record<string, unknown>; hasRaw: boolean } {
  const t = pythonToBlocks(source);
  return { workspace: translationToWorkspace(t), hasRaw: translationHasRaw(t) };
}

/** A statement the generator writes on its own (device handles, `_scr`, helper functions, …). */
export function isBoilerplate(s: Stmt, source: string): boolean {
  return getTemplates().knownDefs.has(dump(s, source));
}
