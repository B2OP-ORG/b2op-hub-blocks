export const PORT_DROPDOWN = [["A", "A"], ["B", "B"], ["C", "C"], ["D", "D"]] as const;

export const COLOR_OPTIONS = [
  ["black", "BLACK"],
  ["pink", "PINK"],
  ["purple", "PURPLE"],
  ["blue", "BLUE"],
  ["light blue", "LIGHTBLUE"],
  ["cyan", "CYAN"],
  ["green", "GREEN"],
  ["yellow", "YELLOW"],
  ["orange", "ORANGE"],
  ["red", "RED"],
  ["white", "WHITE"],
  ["none", "NONE"],
] as const;

export const BUTTON_OPTIONS = [
  ["center", "center"],
  ["up", "up"],
  ["down", "down"],
  ["left", "left"],
  ["right", "right"],
] as const;

export const IMU_AXIS = [
  ["pitch", "pitch"],
  ["yaw", "yaw"],
  ["roll", "roll"],
] as const;

/** Hue shared by the Control category, its blocks and Blockly's loop blocks (theme). */
export const CONTROL_COLOUR = "45";

/** Hat / event blocks. */
export const EVENT_BLOCKS = [
  {
    type: "when_program_starts",
    args0: [
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 45,
  },
  {
    type: "program_forever",
    args0: [
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 45,
  },
  {
    type: "hub_wait",
    args0: [{ type: "input_value", name: "SECONDS", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 45,
    inputsInline: true,
  },
  {
    type: "hub_quit",
    previousStatement: null,
    colour: 45,
  },
] as const;

export const HUB_BLOCKS = [
  {
    type: "hub_led_color",
    args0: [{ type: "input_value", name: "COLOR", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    inputsInline: true,
  },
  {
    type: "hub_led_rgb",
    args0: [
      { type: "input_value", name: "R", check: "Number" },
      { type: "input_value", name: "G", check: "Number" },
      { type: "input_value", name: "B", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    inputsInline: true,
  },
  {
    type: "hub_button_pressed",
    args0: [{ type: "field_dropdown", name: "BTN", options: [...BUTTON_OPTIONS] }],
    output: "Boolean",
    colour: 210,
  },
  {
    type: "on_button_pressed",
    args0: [
      { type: "field_dropdown", name: "BTN", options: [...BUTTON_OPTIONS] },
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 210,
  },
  {
    type: "hub_stop_callbacks",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
  },
  {
    type: "hub_imu_axis",
    args0: [{ type: "field_dropdown", name: "AXIS", options: [...IMU_AXIS] }],
    output: "Number",
    colour: 210,
  },
  {
    type: "hub_imu_reset",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
  },
  {
    type: "hub_poweroff",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
  },
  {
    type: "color_literal",
    args0: [{ type: "field_dropdown", name: "COLOR", options: [...COLOR_OPTIONS] }],
    output: "Number",
    colour: 210,
  },
] as const;
