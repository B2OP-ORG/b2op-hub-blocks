// Board capabilities sent in HELLO (protocol 1.4+): what the board has
// (`features`, for block filtering) and the GPIOs a program may use directly
// (`pins`, for pin pickers). See docs/source/hub/protocol.rst in the firmware.

/**
 * Feature names the firmware derives from Board.h HAS_* flags. Hosts ignore
 * names they don't know, so this list only documents the current ones.
 */
export const KNOWN_BOARD_FEATURES = [
  "lpf2",    // LPF2 motor / sensor ports
  "lcd",     // built-in screen (LVGL)
  "buttons", // hub buttons
  "imu",     // motion sensor
  "rgb_led", // hub status LED
  "power",   // software power-off
  "battery", // battery monitor
  "sd",      // SD card
  "audio",   // I2S audio amplifier
  "net",     // hub.net messages between hubs (ESP-NOW; protocol 1.6+)
  "live",    // LIVE stream + live sessions, EXEC EVAL (protocol 1.7+; always present there)
] as const;

export type KnownBoardFeature = (typeof KNOWN_BOARD_FEATURES)[number];
/** A feature name (known or from newer firmware). */
export type BoardFeature = KnownBoardFeature | (string & {});

/** One GPIO a program may use (every listed pin does digital in / out). */
export interface BoardPin {
  /** Native ESP32 GPIO number (what machine.Pin takes). */
  gpio: number;
  /** ADC input. */
  adc: boolean;
  /** PWM output. */
  pwm: boolean;
  /** Strapping pin: sampled at reset (boot mode / flash voltage). */
  strapping: boolean;
  /** Short name from the board config ("" when none). */
  label: string;
}

export interface BoardCaps {
  features: readonly BoardFeature[];
  pins: readonly BoardPin[];
}

/** HELLO `features`: "lpf2,lcd,…". */
export function parseFeatureList(s: string): BoardFeature[] {
  return [...new Set(s.split(",").map((f) => f.trim()).filter(Boolean))];
}

/** HELLO `pins`: "gpio:caps:label,…". Malformed entries are skipped; unknown caps letters ignored. */
export function parsePinList(s: string): BoardPin[] {
  const out: BoardPin[] = [];
  const seen = new Set<number>();
  for (const entry of s.split(",")) {
    if (!entry.trim()) continue;
    const [num, caps = "", ...rest] = entry.split(":");
    const gpio = Number(num.trim());
    if (!Number.isInteger(gpio) || gpio < 0 || seen.has(gpio)) continue;
    seen.add(gpio);
    out.push({
      gpio,
      adc: caps.includes("a"),
      pwm: caps.includes("p"),
      strapping: caps.includes("s"),
      label: rest.join(":").trim(),
    });
  }
  return out;
}

/** Inverse of parsePinList (cache / mock). */
export function formatPinList(pins: readonly BoardPin[]): string {
  return pins
    .map((p) => `${p.gpio}:${p.adc ? "a" : ""}${p.pwm ? "p" : ""}${p.strapping ? "s" : ""}:${p.label}`)
    .join(",");
}
