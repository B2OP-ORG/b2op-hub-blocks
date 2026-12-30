import { describe, expect, it, beforeEach } from "vitest";
import * as Blockly from "blockly/core";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import { pythonToBlocks } from "../src/codegen/pythonToBlocks";
import { checkTranslation } from "../src/codegen/translate";
import { workspaceFromPython } from "../src/codegen/pythonToBlocks";

beforeEach(() => registerAllBlocks());

type Spec = Record<string, unknown>;

function ws(start: Spec | null, forever: Spec | null | undefined): Blockly.Workspace {
  const blocks: Spec[] = [];
  if (start !== undefined) {
    const hat: Spec = { type: "when_program_starts" };
    if (start) hat.inputs = { DO: { block: start } };
    blocks.push(hat);
  }
  if (forever !== undefined) {
    const hat: Spec = { type: "program_forever", y: 200 };
    if (forever) hat.inputs = { DO: { block: forever } };
    blocks.push(hat);
  }
  const w = new Blockly.Workspace();
  Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks } }, w);
  return w;
}

const wait = (s: number, next?: Spec): Spec => ({
  type: "hub_wait",
  inputs: { SECONDS: { block: { type: "math_number", fields: { NUM: s } } } },
  ...(next ? { next: { block: next } } : {}),
});
const reset = (next?: Spec): Spec => ({ type: "hub_imu_reset", ...(next ? { next: { block: next } } : {}) });
const clear = (next?: Spec): Spec => ({ type: "lvgl_clear_screen", ...(next ? { next: { block: next } } : {}) });
const noUpdate = (next?: Spec): Spec => ({ type: "lvgl_no_screen_update", ...(next ? { next: { block: next } } : {}) });
const whileTrue = (body: Spec, next?: Spec): Spec => ({
  type: "controls_whileUntil",
  fields: { MODE: "WHILE" },
  inputs: { BOOL: { block: { type: "logic_boolean", fields: { BOOL: "TRUE" } } }, DO: { block: body } },
  ...(next ? { next: { block: next } } : {}),
});

describe("repeat forever", () => {
  it("emits setup then while True with a 10 ms pause", () => {
    const py = workspaceToPython(ws({ type: "hub_poweroff" }, reset()));
    expect(py).toContain("import time");
    expect(py).toMatch(/hub\.powerOff\(\)\nwhile True:\n {4}hub\.imu\.reset\(\)\n {4}time\.sleep_ms\(10\)\n$/);
  });

  it("adds no pause when the last block is a wait", () => {
    const py = workspaceToPython(ws(null, reset(wait(1))));
    expect(py).toMatch(/while True:\n {4}hub\.imu\.reset\(\)\n {4}time\.sleep\(1\)\n$/);
    expect(py).not.toContain("sleep_ms");
  });

  it("still pauses when a wait is not last", () => {
    const py = workspaceToPython(ws(null, wait(1, reset())));
    expect(py).toMatch(/time\.sleep\(1\)\n {4}hub\.imu\.reset\(\)\n {4}time\.sleep_ms\(10\)\n$/);
  });

  it("empty forever is just the pause", () => {
    const py = workspaceToPython(ws(null, null));
    expect(py).toMatch(/while True:\n {4}time\.sleep_ms\(10\)\n$/);
    expect(py).not.toContain("pass");
  });

  it("updates the screen when LVGL is used in setup only", () => {
    const py = workspaceToPython(ws(clear(), reset()));
    expect(py).toMatch(/while True:\n {4}hub\.imu\.reset\(\)\n {4}lv\.timer_handler\(\)\n {4}time\.sleep_ms\(10\)\n$/);
  });

  it("no screen update without LVGL", () => {
    expect(workspaceToPython(ws(null, reset()))).not.toContain("timer_handler");
  });
});

describe("don't update screen in this loop", () => {
  it("suppresses the update in repeat forever, emits nothing", () => {
    const py = workspaceToPython(ws(clear(), noUpdate(reset())));
    expect(py).not.toContain("timer_handler");
    expect(py).not.toContain("no-screen-update");
    expect(py).toMatch(/while True:\n {4}hub\.imu\.reset\(\)\n {4}time\.sleep_ms\(10\)\n$/);
  });

  it("only affects the loop it is directly in", () => {
    // Outer loop has the block, inner loop doesn't: only the inner one updates.
    const py = workspaceToPython(ws(clear(whileTrue(noUpdate(whileTrue(reset()))))));
    expect((py.match(/lv\.timer_handler\(\)/g) ?? []).length).toBe(1);
    expect(py).toMatch(/ {8}hub\.imu\.reset\(\)\n {8}lv\.timer_handler\(\)\n$/);
  });

  it("inner block does not suppress the outer loop", () => {
    const py = workspaceToPython(ws(clear(whileTrue(whileTrue(noUpdate(reset()))))));
    expect((py.match(/lv\.timer_handler\(\)/g) ?? []).length).toBe(1);
    expect(py).toMatch(/ {8}hub\.imu\.reset\(\)\n {4}lv\.timer_handler\(\)\n$/);
  });

  it("is ignored as the last block when deciding the pause", () => {
    const py = workspaceToPython(ws(null, wait(1, noUpdate())));
    expect(py).not.toContain("sleep_ms");
  });

  it("outside a loop it emits nothing", () => {
    const py = workspaceToPython(ws(noUpdate(reset())));
    expect(py).not.toContain("no-screen-update");
    expect(py).toContain("hub.imu.reset()");
  });

  it("in a function it emits nothing", () => {
    const def = {
      type: "procedures_defnoreturn", fields: { NAME: "tick" }, x: 400,
      inputs: { STACK: { block: reset(noUpdate()) } },
    };
    const w = new Blockly.Workspace();
    Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks: [def] } }, w);
    const py = workspaceToPython(w);
    expect(py).not.toContain("no-screen-update");
    expect(py).toContain("def tick():\n    hub.imu.reset()\n");
  });

  it("alone in a branch leaves a valid branch", () => {
    const ifElse: Spec = {
      type: "controls_if", extraState: { hasElse: true },
      inputs: {
        IF0: { block: { type: "logic_boolean", fields: { BOOL: "TRUE" } } },
        DO0: { block: noUpdate() },
        ELSE: { block: noUpdate(noUpdate()) },
      },
    };
    const py = workspaceToPython(ws(ifElse));
    expect(py).toBe("if True:\n    pass\nelse:\n    pass\n");
  });

  it("alone in a branch of a function, with a comment", () => {
    const def = {
      type: "procedures_defnoreturn", fields: { NAME: "tick" },
      inputs: { STACK: { block: {
        type: "controls_if",
        inputs: {
          IF0: { block: { type: "logic_boolean", fields: { BOOL: "TRUE" } } },
          DO0: { block: { ...noUpdate(), icons: { comment: { text: "quiet", pinned: false, height: 80, width: 160 } } } },
        },
        next: { block: reset() },
      } } },
    };
    const w = new Blockly.Workspace();
    Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks: [def] } }, w);
    const py = workspaceToPython(w);
    expect(py).toContain("def tick():\n    if True:\n        # quiet\n        pass\n    hub.imu.reset()\n");
  });

  it("alone in a loop leaves a valid body", () => {
    const py = workspaceToPython(ws(whileTrue(noUpdate())));
    expect(py).toMatch(/while True:\n {4}pass\n$/);
  });
});

describe("repeat forever ← Python", () => {
  it("round-trips setup + forever", async () => {
    const py = workspaceToPython(ws({ type: "hub_poweroff" }, reset()));
    const t = pythonToBlocks(py);
    expect(t.main?.type).toBe("hub_poweroff");
    expect(t.forever?.chain?.type).toBe("hub_imu_reset");
    expect(t.forever?.chain?.next).toBeUndefined();
    const check = await checkTranslation(py);
    expect(check.roundTripOk).toBe(true);
  });

  it("round-trips forever ending in a wait", async () => {
    const py = workspaceToPython(ws(null, reset(wait(1))));
    expect(pythonToBlocks(py).forever?.chain?.next?.block.type).toBe("hub_wait");
    expect((await checkTranslation(py)).roundTripOk).toBe(true);
  });

  it("round-trips an empty forever", async () => {
    const py = workspaceToPython(ws(null, null));
    const t = pythonToBlocks(py);
    expect(t.forever).toBeDefined();
    expect(t.forever?.chain).toBeUndefined();
    expect((await checkTranslation(py)).roundTripOk).toBe(true);
  });

  it("keeps a plain while True (no pause) in the start hat", () => {
    const py = workspaceToPython(ws(whileTrue(reset())));
    const t = pythonToBlocks(py);
    expect(t.forever).toBeUndefined();
    expect(t.main?.type).toBe("controls_whileUntil");
  });

  it("puts both hats in the workspace", () => {
    const py = workspaceToPython(ws({ type: "hub_poweroff" }, reset()));
    const state = workspaceFromPython(py).workspace as { blocks: { blocks: Spec[] } };
    expect(state.blocks.blocks.map((b) => b.type)).toEqual(["when_program_starts", "program_forever"]);
  });
});
