import { describe, expect, it, beforeEach } from "vitest";
import * as Blockly from "blockly/core";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import { migrateWorkspaceState } from "../src/blocks/migrate";

beforeEach(() => {
  registerAllBlocks();
});

function underProgramHat(inner: object): object {
  return {
    blocks: {
      languageVersion: 0,
      blocks: [{ type: "when_program_starts", inputs: { DO: { block: inner } } }],
    },
  };
}

function makeWorkspace(state: object): Blockly.Workspace {
  const ws = new Blockly.Workspace();
  Blockly.serialization.workspaces.load(state, ws);
  return ws;
}

describe("workspaceToPython", () => {
  it("emits nothing for empty workspace", () => {
    const ws = new Blockly.Workspace();
    expect(workspaceToPython(ws)).toBe("");
  });

  it("ignores blocks not attached to a hat", () => {
    const ws = makeWorkspace({
      blocks: {
        languageVersion: 0,
        blocks: [
          {
            type: "motor_start_power",
            fields: { PORT: "A" },
            inputs: { POWER: { block: { type: "math_number", fields: { NUM: 50 } } } },
          },
        ],
      },
    });
    const py = workspaceToPython(ws);
    expect(py).not.toContain("startPower");
  });

  it("emits program body at top level under when_program_starts", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "motor_start_power",
        fields: { PORT: "A" },
        inputs: { POWER: { block: { type: "math_number", fields: { NUM: 50 } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).not.toContain("b2op-hub-blocks");
    expect(py.startsWith("import hub, lpf2")).toBe(true);
    expect(py).toContain("from lpf2 import devices");
    expect(py).toContain("motor_a = hub.ports.A.device(devices.encoder_motor)");
    expect(py).toContain("motor_a.startPower(50)");
    expect(py).not.toContain("raise");
    expect(py).not.toContain("def setup():");
    expect(py).not.toContain('@on("setup")');
  });

  it("emits hub.powerOff() at top level", () => {
    const ws = makeWorkspace(
      underProgramHat({ type: "hub_poweroff" }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.powerOff()");
    expect(py).not.toContain("def loop():");
  });

  it("emits hub.stop_callbacks() for the stop-button-scripts block", () => {
    const ws = makeWorkspace(
      underProgramHat({ type: "hub_stop_callbacks" }),
    );
    expect(workspaceToPython(ws)).toContain("hub.stop_callbacks()\n");
  });

  it("emits two when_program_starts bodies concatenated", () => {
    const ws = makeWorkspace({
      blocks: {
        languageVersion: 0,
        blocks: [
          { type: "when_program_starts", inputs: { DO: { block: { type: "hub_imu_reset" } } } },
          { type: "when_program_starts", inputs: { DO: { block: { type: "hub_poweroff" } } } },
        ],
      },
    });
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.imu.reset()");
    expect(py).toContain("hub.powerOff()");
  });

  it("dedupes device setup across multiple sensor reads", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "text_print",
        inputs: { TEXT: { block: { type: "distance_get", fields: { PORT: "C" } } } },
        next: {
          block: {
            type: "text_print",
            inputs: { TEXT: { block: { type: "distance_get", fields: { PORT: "C" } } } },
          },
        },
      }),
    );
    const py = workspaceToPython(ws);
    const occurrences = py.match(/distance_sensor_c = hub\.ports\.C\.device\(devices\.distance_sensor\)/g) ?? [];
    expect(occurrences.length).toBe(1);
  });

  it("gives each device kind on a port its own handle", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "text_print",
        inputs: { TEXT: { block: { type: "color_get_color", fields: { PORT: "A" } } } },
        next: {
          block: {
            type: "text_print",
            inputs: { TEXT: { block: { type: "distance_get", fields: { PORT: "A" } } } },
          },
        },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("color_sensor_a = hub.ports.A.device(devices.color_sensor)");
    expect(py).toContain("distance_sensor_a = hub.ports.A.device(devices.distance_sensor)");
    expect(py).toContain("print(color_sensor_a.getColorIdx())");
    expect(py).toContain("print(distance_sensor_a.getDistance())");
  });

  it("emits time.sleep() for hub_wait", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "hub_wait",
        inputs: { SECONDS: { block: { type: "math_number", fields: { NUM: 1 } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("time.sleep(1)");
    expect(py).not.toContain("hub.sleep");
  });

  it("emits lpf2.color.RED for color literal block", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "text_print",
        inputs: { TEXT: { block: { type: "color_literal", fields: { COLOR: "RED" } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("lpf2.color.RED");
  });

  it("emits hub.led.setColorIdx for hub_led_color", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "hub_led_color",
        inputs: { COLOR: { shadow: { type: "color_literal", fields: { COLOR: "BLUE" } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.led.setColorIdx(lpf2.color.BLUE)");
  });

  it("hub_led_color accepts a reporter", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "hub_led_color",
        inputs: { COLOR: { block: { type: "color_get_color", fields: { PORT: "A" } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.led.setColorIdx(color_sensor_a.getColorIdx())");
  });

  it("migrates the old dropdown hub_led_color", () => {
    const ws = makeWorkspace(migrateWorkspaceState(
      underProgramHat({ type: "hub_led_color", fields: { COLOR: "GREEN" } }),
    ));
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.led.setColorIdx(lpf2.color.GREEN)");
  });

  it("emits hub.led.setColor for hub_led_rgb", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "hub_led_rgb",
        inputs: {
          R: { block: { type: "math_number", fields: { NUM: 255 } } },
          G: { block: { type: "math_number", fields: { NUM: 0 } } },
          B: { block: { type: "math_number", fields: { NUM: 128 } } },
        },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.led.setColor(255, 0, 128)");
  });

  it("emits hub.imu.acceleration.x", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "text_print",
        inputs: { TEXT: { block: { type: "hub_imu_accel", fields: { AXIS: "x" } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.imu.acceleration.x");
  });

  it("emits hub.log.setLevel(1)", () => {
    const ws = makeWorkspace(underProgramHat({ type: "hub_log_level", fields: { LEVEL: "1" } }));
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.log.setLevel(1)");
  });

  it("emits LCD backlight on", () => {
    const ws = makeWorkspace(underProgramHat({ type: "hub_lcd_backlight", fields: { STATE: "on" } }));
    const py = workspaceToPython(ws);
    expect(py).toContain("hub.lcd.on()");
  });

  it("emits motor setAccTime with profile", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "motor_set_acc_time",
        fields: { PORT: "A", PROFILE: "1" },
        inputs: { MS: { block: { type: "math_number", fields: { NUM: 500 } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("motor_a = hub.ports.A.device(devices.encoder_motor)");
    expect(py).toContain("motor_a.setAccTime(500, 1)");
  });

  it("emits basic_motor_power via typed-device startPower", () => {
    const ws = makeWorkspace(
      underProgramHat({
        type: "basic_motor_power",
        fields: { PORT: "B" },
        inputs: { POWER: { block: { type: "math_number", fields: { NUM: 75 } } } },
      }),
    );
    const py = workspaceToPython(ws);
    expect(py).toContain("basic_motor_b = hub.ports.B.device(devices.basic_motor)");
    expect(py).toContain("basic_motor_b.startPower(75)");
  });

  it("indents generated blocks with 4 spaces", () => {
    const ws = makeWorkspace(underProgramHat({
      type: "controls_repeat_ext",
      inputs: {
        TIMES: { block: { type: "math_number", fields: { NUM: 3 } } },
        DO: { block: { type: "text_print", inputs: { TEXT: { block: { type: "text", fields: { TEXT: "x" } } } } } },
      },
    }));
    const py = workspaceToPython(ws);
    expect(py).toMatch(/\n {4}print\('x'\)/);
    expect(py).not.toMatch(/\n {2}print/);
  });
});
