// Which board features (HELLO `features`, see device/protocol/boardCaps.ts)
// each block needs. The toolbox leaves out blocks the project's board can't
// run; such blocks already in a workspace stay but get a warning.

import type { BoardFeature, BoardPin } from "../device/protocol/boardCaps";
import { MOTOR_BLOCKS } from "./defs/motor";
import { ADVANCED_MOTOR_BLOCKS } from "./defs/advanced_motor";
import { SENSOR_BLOCKS } from "./defs/sensor";
import { NEOPIXEL_BLOCKS, NEOPIXEL_INIT_TYPES } from "./defs/neopixel";
import { LVGL_BLOCKS } from "./defs/lvgl";
import { SCENE_BLOCKS } from "./defs/scene";
import { NET_BLOCKS } from "./defs/net";
import { currentLanguage, messageFor, t } from "../i18n";

/** Board capabilities the toolbox filters by; null = everything (no board known / tools). */
export interface ToolboxBoard {
  label: string;
  features: readonly BoardFeature[];
  /** GPIOs for pin blocks; empty = no pin blocks. */
  pins: readonly BoardPin[];
}

const typesOf = (defs: readonly { type: string }[]) => defs.map((d) => d.type);

/** Block type → features it needs (all of them). Blocks not listed run anywhere. */
const BLOCK_FEATURES: Record<string, readonly BoardFeature[]> = {
  // Hub
  hub_led_color: ["rgb_led"],
  hub_led_rgb: ["rgb_led"],
  hub_button_pressed: ["buttons"],
  on_button_pressed: ["buttons"],
  hub_imu_axis: ["imu"],
  hub_imu_reset: ["imu"],
  hub_imu_accel: ["imu"],
  hub_imu_gyro: ["imu"],
  hub_imu_calibrated: ["imu"],
  hub_poweroff: ["power"],
  hub_lcd_backlight: ["lcd"],
  hub_lcd_backlight_duty: ["lcd"],
  hub_lcd_fill: ["lcd"],
  port_disable: ["lpf2"],
  port_enable: ["lpf2"],
  // LPF2 motors / sensors
  ...Object.fromEntries([...typesOf(MOTOR_BLOCKS), ...typesOf(ADVANCED_MOTOR_BLOCKS), ...typesOf(SENSOR_BLOCKS)].map((t) => [t, ["lpf2"]])),
  // A NeoPixel strip on an LPF2 port's pin (the GPIO one: see missingFeatures).
  neopixel_init: ["lpf2"],
  // Screen
  ...Object.fromEntries([...typesOf(LVGL_BLOCKS), ...typesOf(SCENE_BLOCKS)].map((t) => [t, ["lcd"]])),
  // Messages between hubs (Wi-Fi chips, firmware protocol 1.6+)
  ...Object.fromEntries(typesOf(NET_BLOCKS).map((t) => [t, ["net"]])),
};

/**
 * Blocks needing at least one of these features (instead of all). `color`
 * values feed the hub LED and the screen.
 */
const BLOCK_ANY_FEATURE: Record<string, readonly BoardFeature[]> = {
  color_literal: ["rgb_led", "lcd"],
  // Stops button and message callbacks.
  hub_stop_callbacks: ["buttons", "net"],
};

/** Toolbox categories needing a feature (dynamic categories, whose blocks aren't listed up front). */
export const CATEGORY_FEATURES: Record<string, BoardFeature> = {
  scenes: "lcd",
};

/** NeoPixel blocks that work on a strip however it was made (LPF2 port pin or GPIO). */
const NEOPIXEL_STRIP_BLOCKS = new Set(typesOf(NEOPIXEL_BLOCKS).filter((t) => !(NEOPIXEL_INIT_TYPES as readonly string[]).includes(t)));

/** Whether the board can drive a NeoPixel strip at all (LPF2 port pins or free GPIOs). */
export function boardHasNeopixel(board: ToolboxBoard | null): boolean {
  return !board || board.features.includes("lpf2") || board.pins.length > 0;
}

/** Features `type` needs that `board` lacks (empty = supported). Pin blocks need a pin table. */
export function missingFeatures(type: string, board: ToolboxBoard | null): BoardFeature[] {
  if (!board) return [];
  const has = new Set(board.features);
  const missing = (BLOCK_FEATURES[type] ?? []).filter((f) => !has.has(f));
  const any = BLOCK_ANY_FEATURE[type];
  if (any && !any.some((f) => has.has(f))) missing.push(any[0]);
  if ((type.startsWith("pin_") || type === "neopixel_init_pin") && board.pins.length === 0) missing.push("pins");
  if (NEOPIXEL_STRIP_BLOCKS.has(type) && !boardHasNeopixel(board)) missing.push("lpf2", "pins");
  return missing;
}

export function blockSupported(type: string, board: ToolboxBoard | null): boolean {
  return missingFeatures(type, board).length === 0;
}

/** Block warning for a block the board can't run, or null. */
export function boardWarning(type: string, board: ToolboxBoard | null): string | null {
  const missing = missingFeatures(type, board);
  if (!board || !missing.length) return null;
  const names = [...new Set(missing)].map((f) => messageFor(`toolbox.features.${f}`) ?? f);
  return t("toolbox.boardWarning", { board: board.label, features: new Intl.ListFormat(currentLanguage(), { type: "disjunction" }).format(names) });
}
