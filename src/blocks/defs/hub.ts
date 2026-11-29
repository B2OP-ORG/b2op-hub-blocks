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
    message0: "when program starts %1 %2",
    args0: [
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 45,
    tooltip: "Runs once when the program starts, before 'repeat forever'. Put setup here: show a scene, reset the motion sensor, set starting values.",
  },
  {
    type: "program_forever",
    message0: "repeat forever %1 %2",
    args0: [
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 45,
    tooltip: "Runs again and again after 'when program starts' has finished, until the program is stopped. A short pause (10 ms) is added after each round unless the last block is a 'wait'.",
  },
  {
    type: "hub_wait",
    message0: "wait %1 seconds",
    args0: [{ type: "input_value", name: "SECONDS", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 45,
    inputsInline: true,
    tooltip: "Sleep for SECONDS (calls time.sleep).",
  },
  {
    type: "hub_quit",
    message0: "quit program",
    previousStatement: null,
    colour: 45,
    tooltip: "Exit the program. Runner shows Done screen.",
  },
] as const;

export const HUB_BLOCKS = [
  {
    type: "hub_led_color",
    message0: "set hub LED to %1",
    args0: [{ type: "input_value", name: "COLOR", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    inputsInline: true,
    tooltip: "Set the hub's built-in LED to a color (color index, e.g. from a 'color' block or a color sensor).",
  },
  {
    type: "hub_led_rgb",
    message0: "set hub LED red %1 green %2 blue %3",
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
    message0: "button %1 pressed?",
    args0: [{ type: "field_dropdown", name: "BTN", options: [...BUTTON_OPTIONS] }],
    output: "Boolean",
    colour: 210,
  },
  {
    type: "on_button_pressed",
    message0: "on button %1 pressed %2 %3",
    args0: [
      { type: "field_dropdown", name: "BTN", options: [...BUTTON_OPTIONS] },
      { type: "input_dummy" },
      { type: "input_statement", name: "DO" },
    ],
    colour: 210,
    tooltip: "Hat. Body runs in its own thread on each press of the selected button (pressing again while it runs starts another copy). Registered via `hub.buttons.on(name)`.",
  },
  {
    type: "hub_stop_callbacks",
    message0: "stop all button scripts",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    tooltip: "Stop every 'on button pressed' script that is still running (hub.stop_callbacks()). From inside a button script it stops the others. They run again on the next press.",
  },
  {
    type: "hub_imu_axis",
    message0: "IMU %1",
    args0: [{ type: "field_dropdown", name: "AXIS", options: [...IMU_AXIS] }],
    output: "Number",
    colour: 210,
  },
  {
    type: "hub_imu_reset",
    message0: "reset IMU",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
  },
  {
    type: "hub_poweroff",
    message0: "power off hub",
    previousStatement: null,
    nextStatement: null,
    colour: 210,
  },
  {
    type: "color_literal",
    message0: "color %1",
    args0: [{ type: "field_dropdown", name: "COLOR", options: [...COLOR_OPTIONS] }],
    output: "Number",
    colour: 210,
  },
] as const;
