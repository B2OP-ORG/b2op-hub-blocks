const VEC_AXIS = [["x", "x"], ["y", "y"], ["z", "z"]] as const;
const LOG_LEVELS = [
  ["error", "0"],
  ["warn", "1"],
  ["info", "2"],
  ["debug", "3"],
] as const;
const LCD_BACKLIGHT = [
  ["on", "on"],
  ["off", "off"],
] as const;
const PORT_DROPDOWN = [["A", "A"], ["B", "B"], ["C", "C"], ["D", "D"]] as const;

/** All tagged advanced:true — revealed by the header Advanced toggle. */
export const ADVANCED_HUB_BLOCKS = [
  {
    type: "hub_imu_accel",
    args0: [{ type: "field_dropdown", name: "AXIS", options: [...VEC_AXIS] }],
    output: "Number",
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_imu_gyro",
    args0: [{ type: "field_dropdown", name: "AXIS", options: [...VEC_AXIS] }],
    output: "Number",
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_imu_calibrated",
    output: "Boolean",
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_log_level",
    args0: [{ type: "field_dropdown", name: "LEVEL", options: [...LOG_LEVELS] }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_lcd_backlight",
    args0: [{ type: "field_dropdown", name: "STATE", options: [...LCD_BACKLIGHT] }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_lcd_backlight_duty",
    args0: [{ type: "input_value", name: "DUTY", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    inputsInline: true,
    advanced: true,
  },
  {
    type: "port_disable",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    advanced: true,
  },
  {
    type: "port_enable",
    args0: [{ type: "field_dropdown", name: "PORT", options: [...PORT_DROPDOWN] }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    advanced: true,
  },
  {
    type: "hub_lcd_fill",
    args0: [{ type: "input_value", name: "COLOR", check: "Number" }],
    previousStatement: null,
    nextStatement: null,
    colour: 210,
    inputsInline: true,
    advanced: true,
  },
] as const;
