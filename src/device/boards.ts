// Board profiles: the physical layout of a device model (ports, buttons, live
// sections), looked up from the model name / revision the device reports.
// Live sections and port lists render from the profile, so a new B2OP board
// with other ports or no buttons needs only a new entry here. (Board-specific
// toolbox / block filtering can hook in here later.)

import { PORT_IDX, type PortIdx } from "./cmdHelpers";

/** Inspector "Live" sections, in display order. */
export type LiveSectionId = "battery" | "buttons" | "orientation" | "ports";

export interface PortDef {
  /** Display name and key in LiveState maps ("A", "LED", …). */
  name: string;
  /** Index on the wire (B2OP CMD port byte). */
  idx: PortIdx;
}

export interface BoardProfile {
  id: string;
  label: string;
  /** Whether a device reporting this model name / revision is this board. */
  match(modelName: string, modelVersion: string): boolean;
  ports: readonly PortDef[];
  /** Button names (keys of LivePatch.buttons). */
  buttons: readonly string[];
  liveSections: readonly LiveSectionId[];
  /** Built-in screen, when the board has one. */
  screen?: { width: number; height: number };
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

/** The B2OP Hub (all hardware revisions so far). */
export const B2OP_HUB_PROFILE: BoardProfile = {
  id: "b2op-hub",
  label: "B2OP Hub",
  match: (name) => name === "B2OP Hub",
  ports: B2OP_PORTS,
  buttons: ["center", "up", "down", "left", "right"],
  liveSections: ["battery", "buttons", "orientation", "ports"],
};

const PROFILES: BoardProfile[] = [B2OP_HUB_PROFILE];

/** Add a profile (checked before the built-in ones). */
export function registerBoardProfile(p: BoardProfile): void {
  PROFILES.unshift(p);
}

/**
 * Profile for a reported model, or `fallback` when none matches (B2OP-protocol
 * devices with an unknown model name, e.g. the simulator, use the hub layout).
 */
export function profileFor(modelName: string, modelVersion: string, fallback: BoardProfile | null = null): BoardProfile | null {
  return PROFILES.find((p) => p.match(modelName, modelVersion)) ?? fallback;
}
