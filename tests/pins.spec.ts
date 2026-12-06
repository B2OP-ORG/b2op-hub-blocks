import { beforeEach, describe, expect, it } from "vitest";
import * as Blockly from "blockly/core";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import { FieldPin, pinLabel, setPinBoard } from "../src/blocks/defs/pins";
import { GENERIC_ESP32S3_PROFILE } from "../src/device/boards";
import { parsePinList } from "../src/device/protocol";

beforeEach(() => {
  registerAllBlocks();
  setPinBoard(GENERIC_ESP32S3_PROFILE.pins);
});

const pin = (n: number, adc = false) => ({ shadow: { type: adc ? "pin_number_adc" : "pin_number", fields: { PIN: String(n) } } });
const num = (n: number) => ({ shadow: { type: "math_number", fields: { NUM: n } } });

function python(...stack: object[]): string {
  const chain = stack.reduceRight<object | undefined>((next, b) => ({ ...b, ...(next ? { next: { block: next } } : {}) }), undefined);
  const ws = new Blockly.Workspace();
  Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks: [{ type: "when_program_starts", inputs: { DO: { block: chain } } }] } }, ws);
  return workspaceToPython(ws);
}

describe("pin picker field", () => {
  it("lists the board's pins, ADC ones only for analog", () => {
    expect(new FieldPin(false).getOptions().map((o) => o[1])).toEqual(GENERIC_ESP32S3_PROFILE.pins.map((p) => String(p.gpio)));
    expect(new FieldPin(true).getOptions().map((o) => o[1])).toEqual(Array.from({ length: 18 }, (_, i) => String(i + 1)));
    expect(pinLabel(GENERIC_ESP32S3_PROFILE.pins[0])).toBe("GPIO 0 · BOOT (boot pin)");
  });

  it("keeps a pin the board doesn't have and flags it", () => {
    setPinBoard(parsePinList("2:p:,4:ap:"));
    const f = new FieldPin(false, "33");
    expect(f.getValue()).toBe("33");
    expect(f.onBoard()).toBe(false);
    expect(f.getOptions().at(-1)).toEqual(["GPIO 33 (not on this device)", "33"]);
    expect(new FieldPin(true, "2").onBoard()).toBe(false); // not an ADC pin
  });
});

describe("pin block code", () => {
  it("digital out / toggle / input with pull / read share cached Pin objects", () => {
    const code = python(
      { type: "pin_write", fields: { LEVEL: "1" }, inputs: { PIN: pin(2) } },
      { type: "pin_toggle", inputs: { PIN: pin(2) } },
      { type: "pin_input_mode", fields: { PULL: "PULL_UP" }, inputs: { PIN: pin(4) } },
      { type: "text_print", inputs: { TEXT: { block: { type: "pin_read", inputs: { PIN: pin(4) } } } } },
    );
    expect(code).toContain("from machine import Pin");
    expect(code).toContain("def _pin(n, mode, pull=-1):");
    expect(code).toContain("_pin(2, Pin.OUT).value(1)");
    expect(code).toContain("_pin_toggle(2)");
    expect(code).toContain("_pin(4, Pin.IN, Pin.PULL_UP)");
    expect(code).toContain("print(_pin(4, Pin.IN).value() == 1)");
  });

  it("analog read and PWM import what they use", () => {
    const code = python(
      { type: "text_print", inputs: { TEXT: { block: { type: "pin_analog_read", fields: { UNIT: "mv" }, inputs: { PIN: pin(5, true) } } } } },
      { type: "pin_pwm", inputs: { PIN: pin(48), FREQ: num(1000), DUTY: num(25) } },
      { type: "pin_pwm_off", inputs: { PIN: pin(48) } },
    );
    expect(code).toContain("from machine import ADC, PWM, Pin");
    expect(code).toContain("print(_analog(5, True))");
    expect(code).toContain("_pwm_set(48, 1000, 25)");
    expect(code).toContain("_pwm_off(48)");
    expect(code).toContain("def _pwm_set(n, freq, duty):");
  });

  it("a computed pin works too", () => {
    const code = python({ type: "pin_write_value", inputs: { PIN: { block: { type: "math_number", fields: { NUM: 7 } } }, VALUE: { shadow: { type: "logic_boolean", fields: { BOOL: "FALSE" } } } } });
    expect(code).toContain("_pin(7, Pin.OUT).value(1 if False else 0)");
  });
});
