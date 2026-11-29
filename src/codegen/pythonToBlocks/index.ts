import { stripBlocksHeader } from "../../project/format";
import { classifyDeviceGroup } from "./deviceGroups";
import { chain } from "./helpers";
import { type Group, type Line, groupAt, parseLines } from "./lines";
import { type Ctx, refsInGroup, scanRemoteDecls, translateGroups } from "./translate";
import type { ButtonHat, Translation } from "./types";

/**
 * Best-effort Python → Blockly translator used when switching a Python project
 * back to Blocks mode. Handles:
 *
 * - Hub-level statements (LED, buttons, IMU, LCD, log).
 * - Motor + sensor blocks via typed-device setup groups.
 * - Control flow: `if/elif/else`, `while`, `for X in range(...)`.
 * - `print(...)`, simple `NAME = expr` assignments.
 * - Expressions: numbers, strings, booleans, variables, `+ - * / % **`,
 *   comparisons (`== != < > <= >=`), `and/or/not`, list literals `[a,b,c]`,
 *   `len(x)`, unary minus, parenthesized groups.
 * - Remote controller: `remote.<name>` / `remote.get("name")` reads and
 *   `remote.send(id, v)` (id → name from the `remote.create_message` lines).
 *
 * Anything unsupported becomes a `raw_python` block so the code still runs.
 */

export { hasRawBlock, normalizePython } from "./helpers";
export type { BlockSpec, ButtonHat, Translation } from "./types";

// ---------------------------------------------------------------------------
// Main entry
// ---------------------------------------------------------------------------

export function pythonToBlocks(source: string): Translation {
  // The blocks header line is storage metadata, not program code.
  source = stripBlocksHeader(source);
  const lines = parseLines(source);

  const ctx: Ctx = {
    portKind: new Map(),
    keepRaw: new Set(),
    vars: new Set(),
    remoteMsgs: scanRemoteDecls(lines),
  };

  const { groups } = groupAt(lines, 0, lines.length, 0);

  const mainGroups: Group[] = [];
  const buttonHatGroups: { btn: string; body: Line[] }[] = [];
  const BTN_DECO = /^@hub\.buttons\.on\(\s*["'](center|up|down|left|right)["']\s*\)$/;
  for (let i = 0; i < groups.length; i++) {
    const g = groups[i];
    const t = g.header.text;
    const dm = BTN_DECO.exec(t);
    if (dm) {
      const next = groups[i + 1];
      if (next && /^def\s+\w+\(\s*\)\s*:$/.test(next.header.text)) {
        buttonHatGroups.push({ btn: dm[1], body: next.bodyLines });
        i++;
        continue;
      }
    }
    mainGroups.push(g);
  }

  const foreverBody = takeForeverLoop(mainGroups);
  const foreverGroups = foreverBody ? bodyToGroups(foreverBody) : [];
  const btnHatBodyGroups: Group[][] = buttonHatGroups.map((h) => bodyToGroups(h.body));
  const walkable = [...mainGroups, ...foreverGroups, ...btnHatBodyGroups.flat()];
  const walkGroups = (gs: Group[], visit: (g: Group) => void) => {
    for (const g of gs) {
      visit(g);
      const inner = parseLines(g.bodyLines.map((l) => l.raw).join("\n"));
      const base = inner.find((l) => l.text !== "")?.indent ?? 0;
      const { groups: sub } = groupAt(inner, 0, inner.length, base);
      if (sub.length) walkGroups(sub, visit);
    }
  };
  walkGroups(walkable, (g) => {
    const cd = classifyDeviceGroup(g, ctx.portKind);
    if (cd.role === "setup2" && cd.port && cd.kind) ctx.portKind.set(cd.port, cd.kind);
  });
  walkGroups(walkable, (g) => {
    const refs = refsInGroup(g);
    if (refs.size === 0) return;
    const cd = classifyDeviceGroup(g, ctx.portKind);
    if (cd.role === "opaque") for (const p of refs) ctx.keepRaw.add(p);
  });

  const mainSpecs = translateGroups(mainGroups, ctx);
  const forever = foreverBody ? { chain: chain(translateGroups(foreverGroups, ctx)) } : undefined;
  const buttonHats: ButtonHat[] = buttonHatGroups.map((h, i) => ({
    btn: h.btn,
    chain: chain(translateGroups(btnHatBodyGroups[i], ctx)),
  }));

  const variables = [...ctx.vars].map((name) => ({ name, id: name }));
  return { main: chain(mainSpecs), forever, buttonHats, variables };
}

/**
 * `repeat forever`: a final top-level `while True:` whose last statement
 * pauses — the generator's `time.sleep_ms(10)` (dropped) or a `wait` block.
 * Removes that group from `mainGroups` and returns its body, else null.
 */
function takeForeverLoop(mainGroups: Group[]): Line[] | null {
  const loop = mainGroups[mainGroups.length - 1];
  if (loop?.header.text !== "while True:") return null;
  const code = loop.bodyLines.filter((l) => l.text !== "" && !l.text.startsWith("#"));
  // `break` / `continue` need a real loop block around them.
  if (code.some((l) => /^(break|continue)\b/.test(l.text))) return null;
  const base = code[0]?.indent;
  const tail = code.filter((l) => l.indent === base).pop();
  if (!tail) return null;
  const pause = tail.text === "time.sleep_ms(10)";
  if (!pause && !/^time\.sleep\(.+\)$/.test(tail.text)) return null;
  mainGroups.pop();
  return pause ? loop.bodyLines.filter((l) => l !== tail) : loop.bodyLines;
}

function bodyToGroups(bodyLines: Line[]): Group[] {
  if (bodyLines.length === 0) return [];
  const first = bodyLines.find((l) => l.text !== "" && !l.text.startsWith("#"));
  if (!first) return [];
  const baseIndent = first.indent;
  return groupAt(bodyLines, 0, bodyLines.length, baseIndent).groups;
}
