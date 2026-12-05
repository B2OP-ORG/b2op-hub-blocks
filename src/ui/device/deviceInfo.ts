// LPF2 device type names and colours for the Device panel (port lists: device/boards.ts).

import type { Palette } from "../theme";
import i18n from "../../i18n";

const MOTORS = new Set([1, 2, 38, 39, 41, 46, 47, 48, 49, 75, 76, 100, 101]);
const SENSORS = new Set([37, 43, 61, 62, 63]);
const IMU = new Set([57, 58, 59, 40, 54]);

/** Display name of an attached device type (`device.types.<id>`; hex id when unknown). */
export function deviceName(type: number): string {
  const key = `device.types.${type}`;
  return i18n.exists(key) ? i18n.t(key as "device.types.1") : `0x${type.toString(16).padStart(4, "0")}`;
}

/** Colour by device class: motors blue, sensors green, hub LED amber, IMU cyan. */
export function portColor(type: number): string {
  if (!type) return "#3a5a64";
  if (MOTORS.has(type)) return "#60a5fa";
  if (SENSORS.has(type)) return "#4ade80";
  if (type === 23) return "#fbbf24";
  if (IMU.has(type)) return "#67e8f9";
  return "#dff5fb";
}

/** Red (0%) → green (100%). */
export function batteryColor(pct: number): string {
  const hue = Math.round((pct / 100) * 120);
  return `hsl(${hue}, 85%, 48%)`;
}

/** Panel colours (headings, values, separators). */
export function deviceColors(p: Palette) {
  return {
    heading: p.dark ? "#4cc3ff" : "#0e7490",
    value: p.dark ? "#a0d8e8" : "#0b3b48",
    sep: p.dark ? "#132a34" : "#cfe7ee",
  };
}
