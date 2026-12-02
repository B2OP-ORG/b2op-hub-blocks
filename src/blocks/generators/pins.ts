import type { Block } from "blockly";
import { Order, type PythonGenerator } from "blockly/python";

// Pin objects are kept per GPIO: `Pin(n, mode)` would reset a pull resistor
// set earlier, and a pin used for PWM must stop PWM before plain I/O (and
// the other way round).

const KEY_IMPORT = "pins_import";
const KEY_GPIO = "pins_gpio_helper";
const KEY_TOGGLE = "pins_toggle_helper";
const KEY_ADC = "pins_adc_helper";
const KEY_PWM = "pins_pwm_helper";

const GPIO_HELPER = [
  "_gpio = {}",
  "_pwm = {}",
  "",
  "",
  "def _pin(n, mode, pull=-1):",
  "    # GPIO n as an input / output; pull -1 keeps the pull set before.",
  "    if n in _pwm:",
  "        _pwm.pop(n).deinit()",
  "    cur = _gpio.get(n)",
  "    if cur and cur[1] == mode and (pull == -1 or cur[2] == pull):",
  "        return cur[0]",
  "    if pull == -1:",
  "        pull = cur[2] if cur and cur[1] == mode else None",
  "    p = Pin(n, mode, pull)",
  "    _gpio[n] = (p, mode, pull)",
  "    return p",
].join("\n");

const TOGGLE_HELPER = [
  "def _pin_toggle(n):",
  "    p = _pin(n, Pin.OUT)",
  "    p.value(not p.value())",
].join("\n");

const ADC_HELPER = [
  "_adc = {}",
  "",
  "",
  "def _analog(n, mv=False):",
  "    a = _adc.get(n)",
  "    if a is None:",
  "        a = _adc[n] = ADC(n)",
  "    return a.read_uv() // 1000 if mv else a.read()",
].join("\n");

const PWM_HELPER = [
  "def _pwm_set(n, freq, duty):",
  "    _gpio.pop(n, None)",
  "    p = _pwm.get(n)",
  "    if p is None:",
  "        p = _pwm[n] = PWM(n, freq=int(freq))",
  "    else:",
  "        p.freq(int(freq))",
  "    p.duty_u16(int(max(0, min(100, duty)) * 65535 / 100))",
  "",
  "",
  "def _pwm_off(n):",
  "    if n in _pwm:",
  "        _pwm.pop(n).deinit()",
].join("\n");

function defs(gen: PythonGenerator): Record<string, string> {
  return (gen as unknown as { definitions_: Record<string, string> }).definitions_;
}

/** `from machine import …` with every name any pin block so far needed. */
function needs(gen: PythonGenerator, ...names: string[]): void {
  const d = defs(gen);
  const have = new Set((d[KEY_IMPORT] ?? "").replace(/^from machine import /, "").split(", ").filter(Boolean));
  for (const n of names) have.add(n);
  d[KEY_IMPORT] = `from machine import ${[...have].sort().join(", ")}`;
}

function needsGpio(gen: PythonGenerator): void {
  needs(gen, "Pin");
  defs(gen)[KEY_GPIO] = GPIO_HELPER;
}

export function registerPinGenerators(gen: PythonGenerator): void {
  const pin = (block: Block) => gen.valueToCode(block, "PIN", Order.NONE) || "0";

  gen.forBlock["pin_number"] = (block: Block) => [String(Number(block.getFieldValue("PIN")) || 0), Order.ATOMIC];
  gen.forBlock["pin_number_adc"] = gen.forBlock["pin_number"];

  gen.forBlock["pin_write"] = (block: Block) => {
    needsGpio(gen);
    return `_pin(${pin(block)}, Pin.OUT).value(${block.getFieldValue("LEVEL") === "0" ? 0 : 1})\n`;
  };

  gen.forBlock["pin_write_value"] = (block: Block) => {
    needsGpio(gen);
    const v = gen.valueToCode(block, "VALUE", Order.NONE) || "False";
    return `_pin(${pin(block)}, Pin.OUT).value(1 if ${v} else 0)\n`;
  };

  gen.forBlock["pin_toggle"] = (block: Block) => {
    needsGpio(gen);
    defs(gen)[KEY_TOGGLE] = TOGGLE_HELPER;
    return `_pin_toggle(${pin(block)})\n`;
  };

  gen.forBlock["pin_input_mode"] = (block: Block) => {
    needsGpio(gen);
    const pull = block.getFieldValue("PULL");
    return `_pin(${pin(block)}, Pin.IN, ${pull === "PULL_UP" || pull === "PULL_DOWN" ? `Pin.${pull}` : "None"})\n`;
  };

  gen.forBlock["pin_read"] = (block: Block) => {
    needsGpio(gen);
    return [`_pin(${pin(block)}, Pin.IN).value() == 1`, Order.RELATIONAL];
  };

  gen.forBlock["pin_analog_read"] = (block: Block) => {
    needs(gen, "ADC");
    defs(gen)[KEY_ADC] = ADC_HELPER;
    return [`_analog(${pin(block)}${block.getFieldValue("UNIT") === "mv" ? ", True" : ""})`, Order.FUNCTION_CALL];
  };

  gen.forBlock["pin_pwm"] = (block: Block) => {
    needsGpio(gen);
    needs(gen, "PWM");
    defs(gen)[KEY_PWM] = PWM_HELPER;
    const freq = gen.valueToCode(block, "FREQ", Order.NONE) || "1000";
    const duty = gen.valueToCode(block, "DUTY", Order.NONE) || "50";
    return `_pwm_set(${pin(block)}, ${freq}, ${duty})\n`;
  };

  gen.forBlock["pin_pwm_off"] = (block: Block) => {
    needsGpio(gen);
    needs(gen, "PWM");
    defs(gen)[KEY_PWM] = PWM_HELPER;
    return `_pwm_off(${pin(block)})\n`;
  };
}
