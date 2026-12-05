import * as Blockly from "blockly/core";
import type { BoardPin } from "../../device/protocol/boardCaps";
import { t } from "../../i18n";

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
  return `GPIO ${p.gpio}${p.label ? ` · ${p.label}` : ""}${p.strapping ? t("blockFields.bootPin") : ""}`;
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
    if (cur && !opts.some((o) => o[1] === cur)) opts.push([t("blockFields.pinNotOnBoard", { pin: cur }), cur]);
    return opts.length ? opts : [["GPIO 0", "0"]];
  }

  protected override getText_(): string | null {
    const v = this.getValue() ?? "";
    const p = currentPins().find((x) => String(x.gpio) === v && (!this.adcOnly || x.adc));
    return p ? pinLabel(p) : t("blockFields.pinNotOnBoard", { pin: v });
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
      this.setWarningText(f.onBoard() ? null : t(f.adcOnly ? "blockFields.notAnalogPin" : "blockFields.notBoardPin", { pin: f.getValue() ?? "" }), "pin");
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
    args0: [{ type: "field_pin", name: "PIN" }],
    output: "Number",
    colour: PINS_COLOUR,
    extensions: ["pin_on_board_warning"],
  },
  {
    // Shadow / value: one of the board's ADC pins.
    type: "pin_number_adc",
    args0: [{ type: "field_pin", name: "PIN", adc: true }],
    output: "Number",
    colour: PINS_COLOUR,
    extensions: ["pin_on_board_warning"],
  },
  {
    type: "pin_write",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "LEVEL", options: [...LEVEL_OPTIONS] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_write_value",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "VALUE", check: ["Boolean", "Number"] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_toggle",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_input_mode",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "PULL", options: [...PULL_OPTIONS] },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_read",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    output: "Boolean",
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_analog_read",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "field_dropdown", name: "UNIT", options: [...ANALOG_UNITS] },
    ],
    output: "Number",
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_pwm",
    args0: [
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "FREQ", check: "Number" },
      { type: "input_value", name: "DUTY", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
  {
    type: "pin_pwm_off",
    args0: [{ type: "input_value", name: "PIN", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: PINS_COLOUR,
    inputsInline: true,
  },
] as const;
