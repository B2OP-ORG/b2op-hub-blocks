import * as Blockly from "blockly/core";
import type { BoardPin } from "../../device/protocol/boardCaps";

export const PINS_COLOUR = "20";

// ── Pins of the board the editor shows ───────────────────────────────────────

/** Every ESP32-S3 GPIO number: used when the board is unknown (no pin table to go by). */
const ANY_PINS: readonly BoardPin[] = Array.from({ length: 49 }, (_, gpio) => ({ gpio, adc: gpio >= 1 && gpio <= 20, pwm: true, strapping: false, label: "" }));

let boardPins: readonly BoardPin[] | null = null;

/** Pins the pin dropdowns offer (BlocklyView sets them from the file's board; null = unknown board). */
export function setPinBoard(pins: readonly BoardPin[] | null): void {
  boardPins = pins;
}

function currentPins(): readonly BoardPin[] {
  return boardPins && boardPins.length ? boardPins : ANY_PINS;
}

/** Dropdown text of a pin: "GPIO 0 · BOOT", "GPIO 45 (boot pin)". */
export function pinLabel(p: BoardPin): string {
  return `GPIO ${p.gpio}${p.label ? ` · ${p.label}` : ""}${p.strapping ? " (boot pin)" : ""}`;
}

/**
 * Dropdown of the board's pins (ADC-capable ones only with `adc`). Keeps any
 * GPIO number, so a block written for another board keeps its pin; such a
 * pin shows as "(not on this board)".
 */
export class FieldPin extends Blockly.FieldDropdown {
  readonly adcOnly: boolean;

  constructor(adcOnly = false, value?: string) {
    super(() => [["GPIO 0", "0"]]);
    this.adcOnly = adcOnly;
    this.setValue(value ?? this.choices()[0]?.[1] ?? "0");
  }

  static override fromJson(options: Blockly.FieldDropdownFromJsonConfig & { adc?: boolean; value?: string }): FieldPin {
    return new FieldPin(!!options.adc, options.value);
  }

  private choices(): [string, string][] {
    return currentPins().filter((p) => !this.adcOnly || p.adc).map((p) => [pinLabel(p), String(p.gpio)]);
  }

  override getOptions(): Blockly.MenuOption[] {
    const opts: Blockly.MenuOption[] = this.choices();
    const cur = this.getValue();
    if (cur && !opts.some((o) => o[1] === cur)) opts.push([`GPIO ${cur} (not on this board)`, cur]);
    return opts.length ? opts : [["GPIO 0", "0"]];
  }

  protected override getText_(): string | null {
    const v = this.getValue() ?? "";
    const p = currentPins().find((x) => String(x.gpio) === v && (!this.adcOnly || x.adc));
    return p ? pinLabel(p) : `GPIO ${v} (not on this board)`;
  }

  protected override doClassValidation_(newValue?: string): string | null {
    return typeof newValue === "string" && /^\d+$/.test(newValue) ? newValue : null;
  }

  /** Whether the value is one of the board's (ADC) pins. */
  onBoard(): boolean {
    const v = this.getValue();
    return currentPins().some((p) => String(p.gpio) === v && (!this.adcOnly || p.adc));
  }
}

let registered = false;
export function registerPinField(): void {
  if (registered) return;
  registered = true;
  Blockly.fieldRegistry.register("field_pin", FieldPin);
  Blockly.Extensions.register("pin_on_board_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      const f = this.getField("PIN");
      if (!(f instanceof FieldPin)) return;
      this.setWarningText(f.onBoard() ? null : `GPIO ${f.getValue()} isn't one of this board's ${f.adcOnly ? "analog " : ""}pins.`, "pin");
    });
  });
}

// ── Blocks ───────────────────────────────────────────────────────────────────

const PULL_OPTIONS = [
  ["pull-up", "PULL_UP"],
  ["pull-down", "PULL_DOWN"],
  ["no pull", "NONE"],
] as const;

const LEVEL_OPTIONS = [
  ["high", "1"],
  ["low", "0"],
] as const;

const ANALOG_UNITS = [
  ["0–4095", "raw"],
  ["millivolts", "mv"],
] as const;

/**
 * Raw GPIO access on boards whose config lists free pins (HELLO `pins`).
 * Every block takes the pin as a number; the toolbox fills in a pin picker.
 */
export const PIN_BLOCKS = [
  {
    // Shadow / value: one of the board's pins.
    type: "pin_number",
    message0: "%1",
    args0: [{ type: "field_pin", name: "PIN" }],
    output: "Number",
    colour: PINS_COLOUR,
    extensions: ["pin_on_board_warning"],
    tooltip: "A GPIO pin of the board.",
  },
  {
    // Shadow / value: one of the board's ADC pins.
    type: "pin_number_adc",
    message0: "%1",
    args0: [{ type: "field_pin", name: "PIN", adc: true }],
    output: "Number",
    colour: PINS_COLOUR,
    extensions: ["pin_on_board_warning"],
    tooltip: "A GPIO pin of the board that can read analog values.",
  },
  {
    type: "pin_write",
    message0: "set pin %1 to %2",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "LEVEL", options: [...LEVEL_OPTIONS] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Make the pin an output and set it high (3.3 V) or low (0 V).",
  },
  {
    type: "pin_write_value",
    message0: "set pin %1 to %2",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "VALUE", check: ["Boolean", "Number"] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Make the pin an output: high when the value is true (or not 0), else low.",
  },
  {
    type: "pin_toggle",
    message0: "toggle pin %1",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Make the pin an output and flip it: high becomes low and low becomes high.",
  },
  {
    type: "pin_input_mode",
    message0: "make pin %1 an input with %2",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "PULL", options: [...PULL_OPTIONS] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Pull-up: the pin reads high until something connects it to ground (a button to GND). Pull-down: it reads low until connected to 3.3 V.",
  },
  {
    type: "pin_read",
    message0: "pin %1 is high?",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    output: "Boolean",
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Read the pin as an input: true when it is high. Uses the pull set with 'make pin an input' (none if never set).",
  },
  {
    type: "pin_analog_read",
    message0: "analog value of pin %1 in %2",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "UNIT", options: [...ANALOG_UNITS] },
    ],
    output: "Number",
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Measure the voltage on an analog pin: 0–4095 (0 V – about 3.1 V), or millivolts.",
  },
  {
    type: "pin_pwm",
    message0: "set PWM on pin %1 frequency %2 Hz duty %3 %",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "FREQ", check: "Number" },
      { type: "input_value", name: "DUTY", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Switch the pin on and off FREQ times a second, on for DUTY % of each period (dims an LED, drives a servo or buzzer).",
  },
  {
    type: "pin_pwm_off",
    message0: "stop PWM on pin %1",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
    tooltip: "Stop PWM on the pin.",
  },
] as const;
