import { PORT_DROPDOWN } from "./hub";

export const MOTOR_BLOCKS = [
  {
    type: "motor_start_speed",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "SPEED", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
    inputsInline: true,
  },
  {
    type: "motor_start_power",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "POWER", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
    inputsInline: true,
  },
  {
    type: "motor_stop",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
  },
  {
    type: "motor_run_for_time",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "MS", check: "Number" },
      { type: "input_value", name: "SPEED", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
    inputsInline: true,
  },
  {
    type: "motor_run_for_degrees",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "DEG", check: "Number" },
      { type: "input_value", name: "SPEED", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
    inputsInline: true,
  },
  {
    type: "motor_goto_position",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "DEG", check: "Number" },
      { type: "input_value", name: "SPEED", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
    inputsInline: true,
  },
  {
    type: "motor_reset_encoder",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    previousStatement: null,
    nextStatement: null,
    colour: 160,
  },
] as const;
