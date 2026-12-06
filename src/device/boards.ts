// Board profiles: the physical layout of a device model (ports, buttons, live
// sections) plus its capabilities (features for block filtering, user pins
// for pin blocks), looked up from the model name the device reports in HELLO.
//
// Capabilities: a connected device's HELLO (protocol 1.4+) is authoritative.
// Each HELLO is cached per model name in this browser, so the toolbox knows a
// board's features / pins with nothing connected. Built-in defaults cover the
// boards known when this app was built.

import { PORT_IDX, type PortIdx } from "./cmdHelpers";
import { formatPinList, parseFeatureList, parsePinList, type BoardCaps, type BoardFeature, type BoardPin } from "./protocol/boardCaps";

/** Inspector "Live" sections, in display order. */
export type LiveSectionId = "battery" | "buttons" | "orientation" | "ports";

/** Feature a live section needs (sections of boards without it are hidden). */
const SECTION_FEATURE: Record<LiveSectionId, BoardFeature> = {
  battery: "battery",
  buttons: "buttons",
  orientation: "imu",
  ports: "lpf2",
};

export interface PortDef {
  /** Display name and key in LiveState maps ("A", "LED", …). */
  name: string;
  /** Index on the wire (B2OP CMD port byte). */
  idx: PortIdx;
}

export interface BoardProfile {
  id: string;
  /** HELLO board_name of this model; what projects store as their board. */
  modelName: string;
  label: string;
  /** Whether a device reporting this model name / revision is this board. */
  match(modelName: string, modelVersion: string): boolean;
  ports: readonly PortDef[];
  /** Button names (keys of LivePatch.buttons). */
  buttons: readonly string[];
  liveSections: readonly LiveSectionId[];
  /** Built-in screen, when the board has one. */
  screen?: { width: number; height: number };
  /** What the board has (HELLO `features`), e.g. "lpf2", "lcd". */
  features: readonly BoardFeature[];
  /** GPIOs a program may use directly (HELLO `pins`); empty = no pin blocks. */
  pins: readonly BoardPin[];
}

const B2OP_PORTS: readonly PortDef[] = [
  { name: "A", idx: PORT_IDX.A },
  { name: "B", idx: PORT_IDX.B },
  { name: "C", idx: PORT_IDX.C },
  { name: "D", idx: PORT_IDX.D },
  { name: "E", idx: PORT_IDX.E },
  { name: "F", idx: PORT_IDX.F },
  { name: "LED", idx: PORT_IDX.LED },
  { name: "Accel", idx: PORT_IDX.Accel },
  { name: "Gyro", idx: PORT_IDX.Gyro },
];

export const B2OP_HUB_MODEL = "B2OP Hub";
export const GENERIC_ESP32S3_MODEL = "Generic ESP32-S3";
export const GENERIC_ESP32S3_N32R8V_MODEL = "Generic ESP32-S3 N32R8V";

/** The B2OP Hub (all hardware revisions so far). */
export const B2OP_HUB_PROFILE: BoardProfile = {
  id: "b2op-hub",
  modelName: B2OP_HUB_MODEL,
  label: "B2OP Hub",
  match: (name) => name === B2OP_HUB_MODEL,
  ports: B2OP_PORTS,
  buttons: ["center", "up", "down", "left", "right"],
  liveSections: ["battery", "buttons", "orientation", "ports"],
  features: ["lpf2", "lcd", "buttons", "imu", "rgb_led", "power", "battery", "sd", "audio", "net"],
  pins: [],
};

/** Default of the generic_esp32s3 firmware's BOARD_USER_PINS (ESP32-S3-DevKitC-1 N8R8). */
const GENERIC_ESP32S3_PINS = parsePinList(
  "0:ps:BOOT,1:ap:,2:ap:,3:aps:,4:ap:,5:ap:,6:ap:,7:ap:,8:ap:,9:ap:,10:ap:,11:ap:,12:ap:,13:ap:,14:ap:,15:ap:," +
  "16:ap:,17:ap:,18:ap:,21:p:,38:p:,39:p:,40:p:,41:p:,42:p:,43:p:TX0,44:p:RX0,45:ps:,46:ps:,47:p:,48:p:RGB LED",
);

/** Default of the generic_esp32s3_n32r8v firmware's BOARD_USER_PINS (DevKitC-1 v1.1, WROOM-2-N32R8V: GPIO 47/48 are 1.8 V). */
const GENERIC_ESP32S3_N32R8V_PINS = parsePinList(
  "0:ps:BOOT,1:ap:,2:ap:,3:aps:,4:ap:,5:ap:,6:ap:,7:ap:,8:ap:,9:ap:,10:ap:,11:ap:,12:ap:,13:ap:,14:ap:,15:ap:," +
  "16:ap:,17:ap:,18:ap:,21:p:,38:p:RGB LED,39:p:,40:p:,41:p:,42:p:,43:p:TX0,44:p:RX0,45:ps:,46:ps:,47:p:1.8V,48:p:1.8V",
);

/** An ESP32-S3 module running a generic firmware: no on-board peripherals, raw GPIOs only. */
function genericEsp32s3(id: string, modelName: string, pins: readonly BoardPin[]): BoardProfile {
  return {
    id,
    modelName,
    label: modelName,
    match: (name) => name === modelName,
    ports: [],
    buttons: [],
    liveSections: [],
    features: ["net"],
    pins,
  };
}

/** generic_esp32s3 firmware (8 MB flash modules, e.g. DevKitC-1 N8R8). */
export const GENERIC_ESP32S3_PROFILE = genericEsp32s3("generic-esp32s3", GENERIC_ESP32S3_MODEL, GENERIC_ESP32S3_PINS);

/** generic_esp32s3_n32r8v firmware: same blocks as the generic board, its own pin labels. */
export const GENERIC_ESP32S3_N32R8V_PROFILE = genericEsp32s3("generic-esp32s3-n32r8v", GENERIC_ESP32S3_N32R8V_MODEL, GENERIC_ESP32S3_N32R8V_PINS);

const PROFILES: BoardProfile[] = [B2OP_HUB_PROFILE, GENERIC_ESP32S3_PROFILE, GENERIC_ESP32S3_N32R8V_PROFILE];

/** Add a profile (checked before the built-in ones). */
export function registerBoardProfile(p: BoardProfile): void {
  PROFILES.unshift(p);
}

/** Built-in profile for a reported model, or `fallback` when none matches. */
export function profileFor(modelName: string, modelVersion: string, fallback: BoardProfile | null = null): BoardProfile | null {
  return PROFILES.find((p) => p.match(modelName, modelVersion)) ?? fallback;
}

/** `profile` with the capabilities a device reported; live sections it lacks the features for are dropped. */
export function withCaps(profile: BoardProfile, caps: BoardCaps): BoardProfile {
  const has = new Set(caps.features);
  return {
    ...profile,
    features: caps.features,
    pins: caps.pins,
    liveSections: profile.liveSections.filter((s) => has.has(SECTION_FEATURE[s])),
  };
}

// ── HELLO capability cache (per browser) ─────────────────────────────────────

const CACHE_KEY = "b2op.boardCaps";

/** model name → caps as HELLO sends them (pins as the wire string). */
type CacheShape = Record<string, { features: string; pins: string }>;

let cache: CacheShape | null = null;
const listeners = new Set<() => void>();
/** Bumped on every cache change (stable snapshot for React selectors). */
let cacheVersion = 0;

function loadCache(): CacheShape {
  if (cache) return cache;
  try {
    const raw = localStorage.getItem(CACHE_KEY);
    const parsed = raw ? JSON.parse(raw) as unknown : null;
    cache = parsed && typeof parsed === "object" ? parsed as CacheShape : {};
  } catch {
    cache = {};
  }
  return cache;
}

function cachedCaps(modelName: string): BoardCaps | null {
  const e = loadCache()[modelName];
  if (!e || typeof e.features !== "string" || typeof e.pins !== "string") return null;
  return { features: parseFeatureList(e.features), pins: parsePinList(e.pins) };
}

/** Remember what a device of `modelName` reported, for use with nothing connected. */
export function rememberBoardCaps(modelName: string, caps: BoardCaps): void {
  if (!modelName) return;
  const entry = { features: caps.features.join(","), pins: formatPinList(caps.pins) };
  const cur = loadCache();
  const old = cur[modelName];
  if (old && old.features === entry.features && old.pins === entry.pins) return;
  cache = { ...cur, [modelName]: entry };
  try { localStorage.setItem(CACHE_KEY, JSON.stringify(cache)); } catch { /* quota / private mode */ }
  cacheVersion++;
  for (const l of listeners) l();
}

/** Called whenever remembered capabilities change. Returns an unsubscribe function. */
export function onBoardCapsChange(listener: () => void): () => void {
  listeners.add(listener);
  return () => { listeners.delete(listener); };
}

/** Changes whenever remembered capabilities change. */
export function boardCapsVersion(): number {
  return cacheVersion;
}

/**
 * Profile of a model with nothing connected: the built-in layout (B2OP hub
 * layout for unknown models), capabilities from the last HELLO this browser
 * saw for it, else the built-in defaults. null for an unknown model never seen.
 */
export function boardProfile(modelName: string): BoardProfile | null {
  const builtin = profileFor(modelName, "");
  const caps = cachedCaps(modelName);
  if (builtin) return caps ? withCaps(builtin, caps) : builtin;
  if (!caps) return null;
  return withCaps({ ...B2OP_HUB_PROFILE, id: `model:${modelName}`, modelName, label: modelName, match: (n) => n === modelName }, caps);
}

/** Boards to offer in pickers: built-in ones, then models seen in this browser. */
export function knownBoards(): { modelName: string; label: string }[] {
  const out = PROFILES.map((p) => ({ modelName: p.modelName, label: p.label }));
  for (const name of Object.keys(loadCache())) {
    if (!out.some((b) => b.modelName === name)) out.push({ modelName: name, label: name });
  }
  return out;
}
