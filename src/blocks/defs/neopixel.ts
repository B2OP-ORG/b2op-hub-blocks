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
    message0: "set %1 to NeoPixels on port %2 pin %3 count %4",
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
    tooltip: "Disables the port and creates a NeoPixel strip on the chosen port pin. Place in setup.",
  },
  {
    type: "neopixel_init_pin",
    message0: "set %1 to NeoPixels on pin %2 count %3",
    args0: [
      STRIP_FIELD,
      { type: "input_value", name: "PIN", check: "Number" },
      { type: "input_value", name: "NUM", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    inputsInline: true,
    tooltip: "Creates a NeoPixel strip whose data line is on a GPIO pin of the board. Place in setup.",
  },
  {
    type: "neopixel_set_rgb",
    message0: "set %1 pixel %2 to R %3 G %4 B %5",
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
    tooltip: "Set one pixel (0 = first). Shows after 'update'.",
  },
  {
    type: "neopixel_set_hsv",
    message0: "set %1 pixel %2 to hue %3 sat %4 val %5",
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
    tooltip: "Hue/saturation/value each 0.0-1.0. Hue wraps. Shows after 'update'.",
  },
  {
    type: "neopixel_fill",
    message0: "fill %1 with R %2 G %3 B %4",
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
    tooltip: "Set every pixel to one colour. Shows after 'update'.",
  },
  {
    type: "neopixel_clear",
    message0: "clear %1",
    args0: [STRIP_FIELD],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    tooltip: "Fill all pixels black and write.",
  },
  {
    type: "neopixel_rainbow",
    message0: "rainbow on %1 start hue %2 step %3 sat %4 val %5",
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
    tooltip: "Draw HSV rainbow across the strip and write. Values 0.0-1.0.",
  },
  {
    type: "neopixel_write",
    message0: "update %1",
    args0: [STRIP_FIELD],
    previousStatement: null,
    nextStatement: null,
    colour: NEOPIXEL_COLOUR,
    tooltip: "Push buffered pixel values to the strip.",
  },
  {
    type: "neopixel_length",
    message0: "pixel count of %1",
    args0: [STRIP_FIELD],
    output: "Number",
    colour: NEOPIXEL_COLOUR,
  },
] as const;
