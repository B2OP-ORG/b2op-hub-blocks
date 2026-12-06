import { PORT_DROPDOWN } from "./hub";

export const SENSOR_BLOCKS = [
  {
    type: "color_get_color",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Number",
    colour: 260,
  },
  {
    type: "color_get_reflectivity",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Number",
    colour: 260,
  },
  {
    type: "color_get_rgb",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Array",
    colour: 260,
  },
  {
    type: "color_set_light",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "L1", check: "Number" },
      { type: "input_value", name: "L2", check: "Number" },
      { type: "input_value", name: "L3", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 260,
    inputsInline: true,
  },
  {
    type: "distance_get",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Number",
    colour: 260,
  },
  {
    type: "distance_set_light",
    args0: [
      { type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] },
      { type: "input_value", name: "L1", check: "Number" },
      { type: "input_value", name: "L2", check: "Number" },
      { type: "input_value", name: "L3", check: "Number" },
      { type: "input_value", name: "L4", check: "Number" },
    ],
    previousStatement: null,
    nextStatement: null,
    colour: 260,
    inputsInline: true,
  },
  {
    type: "color_distance_get_color",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Number",
    colour: 260,
  },
  {
    type: "color_distance_get_distance",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    output: "Number",
    colour: 260,
  },
] as const;
