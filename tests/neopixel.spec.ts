import { beforeEach, describe, expect, it } from "vitest";
import * as Blockly from "blockly/core";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import { migrateWorkspaceState } from "../src/blocks/migrate";
import { buildToolbox, neopixelFlyout } from "../src/blocks/toolbox";
import { missingFeatures, type ToolboxBoard } from "../src/blocks/boardFeatures";
import { B2OP_HUB_PROFILE, GENERIC_ESP32S3_PROFILE } from "../src/device/boards";

beforeEach(() => registerAllBlocks());

const num = (n: number) => ({ block: { type: "math_number", fields: { NUM: n } } });
const strip = (id: string) => ({ STRIP: { id } });
const asBoard = (p: typeof B2OP_HUB_PROFILE): ToolboxBoard => ({ label: p.label, features: p.features, pins: p.pins });
const hub = asBoard(B2OP_HUB_PROFILE);
const generic = asBoard(GENERIC_ESP32S3_PROFILE);

function load(state: object): Blockly.Workspace {
  const ws = new Blockly.Workspace();
  Blockly.serialization.workspaces.load(state, ws);
  return ws;
}

const program = (chain: object, variables: object[] = []) => ({
  blocks: { languageVersion: 0, blocks: [{ type: "when_program_starts", inputs: { DO: { block: chain } } }] },
  variables,
});

const STRIPS = [
  { name: "ring", id: "r", type: "NeoPixel" },
  { name: "bar", id: "b", type: "NeoPixel" },
];

describe("NeoPixel strips", () => {
  it("drives several named strips, on GPIO and on a port pin", () => {
    const py = workspaceToPython(load(program({
      type: "neopixel_init_pin", fields: strip("r"),
      inputs: { PIN: { block: { type: "pin_number", fields: { PIN: "5" } } }, NUM: num(12) },
      next: { block: {
        type: "neopixel_init", fields: { ...strip("b"), PORT: "B", PIN: "2" }, inputs: { NUM: num(8) },
        next: { block: {
          type: "neopixel_fill", fields: strip("r"), inputs: { R: num(255), G: num(0), B: num(0) },
          next: { block: { type: "neopixel_write", fields: strip("r"), next: { block: { type: "neopixel_clear", fields: strip("b") } } } },
        } },
      } },
    }, STRIPS)));
    expect(py).toContain("ring = NeoPixel(machine.Pin(5), 12)");
    expect(py).toContain("hub.ports.B.disable()\nbar = NeoPixel(machine.Pin(hub.board.PORT_B_ID_2), 8)");
    expect(py).toContain("ring.fill((255, 0, 0))\nring.write()");
    expect(py).toContain("bar.fill((0, 0, 0))\nbar.write()");
  });

  it("GPIO strips need no lpf2 import", () => {
    const py = workspaceToPython(load(program({
      type: "neopixel_init_pin", fields: strip("r"), inputs: { PIN: { block: { type: "pin_number", fields: { PIN: "5" } } }, NUM: num(4) },
    }, STRIPS)));
    expect(py).not.toContain("lpf2");
  });

  it("declares global only in handlers that create a strip", () => {
    const ws = load({
      blocks: { languageVersion: 0, blocks: [
        { type: "on_button_pressed", fields: { BTN: "center" }, inputs: { DO: { block: {
          type: "neopixel_init_pin", fields: strip("r"), inputs: { PIN: { block: { type: "pin_number", fields: { PIN: "5" } } }, NUM: num(4) },
        } } } },
        { type: "on_button_pressed", fields: { BTN: "up" }, inputs: { DO: { block: { type: "neopixel_write", fields: strip("r") } } } },
      ] },
      variables: STRIPS,
    });
    const py = workspaceToPython(ws);
    expect(py).toMatch(/def _on_btn_center\(\):\n {4}global ring\n/);
    expect(py).toMatch(/def _on_btn_up\(\):\n {4}ring\.write\(\)/);
  });

  it("migrates old single-strip blocks to a strip named leds", () => {
    const old = program({
      type: "neopixel_init", fields: { PORT: "A", PIN: "1" }, inputs: { NUM: num(8) },
      next: { block: { type: "neopixel_write" } },
    });
    const ws = load(migrateWorkspaceState(old));
    expect(ws.getVariableMap().getVariablesOfType("NeoPixel").map((v) => v.getName())).toEqual(["leds"]);
    const py = workspaceToPython(ws);
    expect(py).toContain("leds = NeoPixel(machine.Pin(hub.board.PORT_A_ID_1), 8)\nleds.write()");
  });
});

describe("NeoPixel per board", () => {
  const types = (items: object[]) => items.filter((i) => (i as { kind: string }).kind === "block").map((i) => (i as { type: string }).type);

  it("category shows without advanced blocks on boards with lpf2 or GPIOs", () => {
    const names = (b: ToolboxBoard | null) => (buildToolbox(false, b).contents as { name?: string }[]).map((c) => c.name);
    expect(names(hub)).toContain("NeoPixel");
    expect(names(generic)).toContain("NeoPixel");
    expect(names({ label: "bare", features: [], pins: [] })).not.toContain("NeoPixel");
  });

  it("offers port init only with lpf2 and GPIO init only with free pins", () => {
    const ws = new Blockly.Workspace();
    expect(types(neopixelFlyout(ws, hub))).not.toContain("neopixel_init_pin");
    expect(types(neopixelFlyout(ws, hub))).toContain("neopixel_init");
    expect(types(neopixelFlyout(ws, generic))).not.toContain("neopixel_init");
    expect(types(neopixelFlyout(ws, generic))).toEqual(expect.arrayContaining(["neopixel_init_pin", "neopixel_fill", "neopixel_write"]));
    expect(missingFeatures("neopixel_fill", { label: "bare", features: [], pins: [] }).length).toBeGreaterThan(0);
  });

  it("flyout blocks use the preferred strip, else the first by name", () => {
    const ws = load({ variables: STRIPS });
    const stripOf = (items: object[]) => (items[1] as { fields?: { STRIP?: { name: string } } }).fields?.STRIP?.name;
    expect(stripOf(neopixelFlyout(ws, generic))).toBe("bar");
    expect(stripOf(neopixelFlyout(ws, generic, "ring"))).toBe("ring");
  });
});
