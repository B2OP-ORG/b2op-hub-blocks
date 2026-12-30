// Vitest setup file used by desktop-codegen.mjs: records every workspace the tests generate
// Python for, with the scenes and remote names the generator saw, as golden cases for the
// desktop app. Writes <B2OP_CODEGEN_RECORD>/<spec file>.json after each spec file.

import { afterAll, beforeEach, expect, vi } from "vitest";
import { writeFileSync } from "node:fs";
import { pythonGenerator } from "blockly/python";
import { basename, join } from "node:path";

interface Recorded {
  name: string;
  workspace: unknown;
  scenes: unknown[];
  remotes: unknown[];
  python: string;
  /** Scene modules the generator's name database reserves (it keeps the ones of its first run). */
  reserved: string[];
}

/** Reserved words before the web modules add theirs. */
const PRISTINE = new Set((pythonGenerator as unknown as { RESERVED_WORDS_: string }).RESERVED_WORDS_.split(","));
(globalThis as unknown as { __b2opPristine: Set<string> }).__b2opPristine = PRISTINE;

const state = globalThis as unknown as { __b2opRecorded: Recorded[]; __b2opTest: string };
state.__b2opRecorded = [];
state.__b2opTest = "";

vi.mock("../src/codegen/pythonToBlocks", async (importOriginal) => {
  const original = await importOriginal<typeof import("../src/codegen/pythonToBlocks")>();
  if ((process.env.B2OP_CODEGEN_RECORD_KIND ?? "codegen") !== "toBlocks") return original;
  const scenes = await import("../src/scene/registry");
  const remotes = await import("../src/remote/registry");
  const { DEVICE_VAR_NAMES } = await import("../src/blocks/setup");
  const { NET_HANDLER_PARAMS } = await import("../src/blocks/defs/net");
  const { pythonGenerator: gen } = await import("blockly/python");
  const base = new Set([...(globalThis as unknown as { __b2opPristine: Set<string> }).__b2opPristine, ...DEVICE_VAR_NAMES, ...NET_HANDLER_PARAMS]);
  const record = (python: string, workspace: unknown) => {
    const g = globalThis as unknown as { __b2opRecorded: Recorded[]; __b2opTest: string };
    const counts = g.__b2opRecorded.filter((r) => r.name.startsWith(g.__b2opTest)).length;
    g.__b2opRecorded.push({
      name: counts ? `${g.__b2opTest} #${counts + 1}` : g.__b2opTest,
      workspace: JSON.stringify(workspace),
      scenes: scenes.sceneList().map((s) => ({ module: s.module, widgets: s.widgets.map((w) => ({ name: w.name, kind: w.kind })) })),
      remotes: remotes.remoteSymbols().map((s) => ({ name: s.name, id: s.id, type: s.type, role: s.role })),
      python,
      reserved: [...((gen as unknown as { nameDB_?: { reservedWords: Set<string> } }).nameDB_?.reservedWords ?? [])].filter((w) => !base.has(w)).sort(),
    });
  };
  return {
    ...original,
    pythonToBlocks: (source: string) => {
      const t = original.pythonToBlocks(source);
      record(source, original.translationToWorkspace(t));
      return t;
    },
    workspaceFromPython: (source: string) => {
      const out = original.workspaceFromPython(source);
      record(source, out.workspace);
      return out;
    },
  };
});

vi.mock("../src/codegen/pythonGen", async (importOriginal) => {
  const original = await importOriginal<typeof import("../src/codegen/pythonGen")>();
  const Blockly = await import("blockly/core");
  const scenes = await import("../src/scene/registry");
  const remotes = await import("../src/remote/registry");
  const { DEVICE_VAR_NAMES } = await import("../src/blocks/setup");
  const { NET_HANDLER_PARAMS } = await import("../src/blocks/defs/net");
  const { pythonGenerator: gen } = await import("blockly/python");
  const base = new Set([...(globalThis as unknown as { __b2opPristine: Set<string> }).__b2opPristine, ...DEVICE_VAR_NAMES, ...NET_HANDLER_PARAMS]);
  if ((process.env.B2OP_CODEGEN_RECORD_KIND ?? "codegen") !== "codegen") return original;
  return {
    ...original,
    workspaceToPython: (ws: import("blockly").Workspace) => {
      const python = original.workspaceToPython(ws);
      const g = globalThis as unknown as { __b2opRecorded: Recorded[]; __b2opTest: string };
      const counts = g.__b2opRecorded.filter((r) => r.name.startsWith(g.__b2opTest)).length;
      g.__b2opRecorded.push({
        name: counts ? `${g.__b2opTest} #${counts + 1}` : g.__b2opTest,
        workspace: JSON.stringify(Blockly.serialization.workspaces.save(ws)),
        scenes: scenes.sceneList().map((s) => ({ module: s.module, widgets: s.widgets.map((w) => ({ name: w.name, kind: w.kind })) })),
        remotes: remotes.remoteSymbols().map((s) => ({ name: s.name, id: s.id, type: s.type, role: s.role })),
        python,
        reserved: [...((gen as unknown as { nameDB_: { reservedWords: Set<string> } }).nameDB_.reservedWords)].filter((w) => !base.has(w)).sort(),
      });
      return python;
    },
  };
});

/** Fixed ids: Blockly's genUid() uses Math.random. */
function seedRandom(): void {
  let s = 0x2545f491;
  Math.random = () => {
    s ^= s << 13; s >>>= 0;
    s ^= s >>> 17;
    s ^= s << 5; s >>>= 0;
    return s / 0x100000000;
  };
}

beforeEach((context) => {
  seedRandom();
  const file = basename(expect.getState().testPath ?? "");
  state.__b2opTest = `${file.replace(/\.spec\.ts$/, "")}: ${context.task.name}`;
});

afterAll(() => {
  const dir = process.env.B2OP_CODEGEN_RECORD;
  const file = basename(expect.getState().testPath ?? "unknown");
  if (dir) writeFileSync(join(dir, file + ".json"), JSON.stringify(state.__b2opRecorded));
});
