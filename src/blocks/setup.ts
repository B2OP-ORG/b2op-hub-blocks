import type { PythonGenerator } from "blockly/python";

export type Port = "A" | "B" | "C" | "D";
export type DeviceKind =
  | "color_sensor"
  | "distance_sensor"
  | "color_distance_sensor"
  | "motor"
  | "basic_motor";

/** MicroPython class name in `lpf2.devices` for each internal DeviceKind slug. */
export const DEVICE_CLASS: Record<DeviceKind, string> = {
  motor: "encoder_motor",
  basic_motor: "basic_motor",
  color_sensor: "color_sensor",
  distance_sensor: "distance_sensor",
  color_distance_sensor: "color_distance_sensor",
};

/** Variable-name prefix of each kind's device handle (`motor_a`, `color_sensor_b`, ...). */
export const DEVICE_VAR_PREFIX: Record<DeviceKind, string> = {
  motor: "motor",
  basic_motor: "basic_motor",
  color_sensor: "color_sensor",
  distance_sensor: "distance_sensor",
  color_distance_sensor: "color_distance_sensor",
};

export const PORTS: readonly Port[] = ["A", "B", "C", "D"];

/** Every possible device handle name (reserved: user variables must not shadow them). */
export const DEVICE_VAR_NAMES: readonly string[] = PORTS.flatMap((p) =>
  (Object.keys(DEVICE_VAR_PREFIX) as DeviceKind[]).map((k) => devVar(p, k)),
);

const KEY_LPF2_IMPORT = "hub_lpf2_import";
const KEY_DEVICES_IMPORT = "hub_devices_import";
const KEY_SETUP_PREFIX = "hub_setup_";
const KEY_LVGL_IMPORT = "lvgl_import";
const KEY_LVGL_SCR = "lvgl_scr";
const KEY_TIME_IMPORT = "time_import";

export function needsLpf2(gen: PythonGenerator): void {
  (gen as unknown as { definitions_: Record<string, string> }).definitions_[KEY_LPF2_IMPORT] = "import hub, lpf2";
}

export function needsDevices(gen: PythonGenerator): void {
  needsLpf2(gen);
  (gen as unknown as { definitions_: Record<string, string> }).definitions_[KEY_DEVICES_IMPORT] = "from lpf2 import devices";
}

/**
 * LVGL setup. The firmware initialises LVGL (and clears the screen) before a
 * program starts, so no `hub.lcd.init()` (that would restart it). Nothing
 * redraws the screen during the program except its own `lv.timer_handler()`
 * calls (loops add one, see generators/loops.ts). The import is its own
 * definition so Blockly's finish() hoists it with the other imports.
 */
export function needsLvgl(gen: PythonGenerator): void {
  needsLpf2(gen);
  const defs = (gen as unknown as { definitions_: Record<string, string> }).definitions_;
  defs[KEY_LVGL_IMPORT] = "import lvgl as lv";
  defs[KEY_LVGL_SCR] = "_scr = lv.screen_active()";
}

/** Only `import lvgl as lv` — for code that never touches `_scr`. */
export function needsLvglImport(gen: PythonGenerator): void {
  (gen as unknown as { definitions_: Record<string, string> }).definitions_[KEY_LVGL_IMPORT] = "import lvgl as lv";
}

export function needsTime(gen: PythonGenerator): void {
  (gen as unknown as { definitions_: Record<string, string> }).definitions_[KEY_TIME_IMPORT] = "import time";
}

export function isLvglUsed(gen: PythonGenerator): boolean {
  return KEY_LVGL_IMPORT in (gen as unknown as { definitions_: Record<string, string> }).definitions_;
}

/**
 * Device handle for `kind` on `port`. The setup line is a typed handle from
 * the firmware (`port.device(cls)`): it always exists and quietly does
 * nothing (readings 0) unless a device of that kind is plugged in, so a
 * wrong or missing device never stops the program, and plugging the right
 * one in later just works. Different kinds on one port get separate handles.
 */
export function registerDevice(gen: PythonGenerator, port: Port, kind: DeviceKind): string {
  needsDevices(gen);
  const name = devVar(port, kind);
  (gen as unknown as { definitions_: Record<string, string> }).definitions_[`${KEY_SETUP_PREFIX}${port}_${kind}`] =
    `${name} = hub.ports.${port}.device(devices.${DEVICE_CLASS[kind]})`;
  return name;
}

export function devVar(port: Port, kind: DeviceKind): string {
  return `${DEVICE_VAR_PREFIX[kind]}_${port.toLowerCase()}`;
}
