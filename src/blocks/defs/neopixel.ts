import { PORT_DROPDOWN } from "./hub";

const PIN_DROPDOWN = [["1", "1"], ["2", "2"]] as const;

export const NEOPIXEL_COLOUR = "120";
/** Blockly variable type of a NeoPixel strip. */
export const NEOPIXEL_VAR_TYPE = "NeoPixel";
/** Name of the strip a fresh toolbox block uses (and old single-strip projects migrate to). */
export const DEFAULT_STRIP_NAME = "strip";
/** The one strip of projects saved before strips had names. */
export const LEGACY_STRIP_NAME = "leds";

/** Strip picker: a Blockly variable of type NeoPixel. */
const STRIP_FIELD = {
  type: "field_variable",
  name: "STRIP",
  variable: DEFAULT_STRIP_NAME,
  variableTypes: [NEOPIXEL_VAR_TYPE],
  defaultType: NEOPIXEL_VAR_TYPE,
} as const;

/** Blocks that create a strip (assign the STRIP variable); every other NeoPixel block only uses one. */
export const NEOPIXEL_INIT_TYPES = ["neopixel_init", "neopixel_init_pin"] as const;

/**
 * NeoPixel (WS2812) blocks. Each strip is a Blockly variable of type
 * NeoPixel, created on an LPF2 port pin (the port is disabled) or on a free
 * GPIO of the board.
 */
export const NEOPIXEL_BLOCKS = [
  {
    type: "neopixel_init",
    args0: [
      STRIP_FIELD,
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "field_dropdown", name: "PIN", options: [...PIN_DROPDOWN] },
      { type: "input_value", name: "NUM", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_init_pin",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "NUM", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_set_rgb",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "INDEX", check: "Number" },
      { type: "input_value", name: "R", check: "Number" },
      { type: "input_value", name: "G", check: "Number" },
      { type: "input_value", name: "B", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_set_hsv",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "INDEX", check: "Number" },
      { type: "input_value", name: "H", check: "Number" },
      { type: "input_value", name: "S", check: "Number" },
      { type: "input_value", name: "V", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_fill",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "R", check: "Number" },
      { type: "input_value", name: "G", check: "Number" },
      { type: "input_value", name: "B", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_clear",
    args0: [STRIP_FIELD],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
  },
  {
    type: "neopixel_rainbow",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "START", check: "Number" },
      { type: "input_value", name: "STEP", check: "Number" },
      { type: "input_value", name: "SAT", check: "Number" },
      { type: "input_value", name: "VAL", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
  },
  {
    type: "neopixel_write",
    args0: [STRIP_FIELD],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
  },
  {
    type: "neopixel_length",
    args0: [STRIP_FIELD],
    output: "Number",
    colour: NEOPIXEL_COLOUR,
  },
] as const;
