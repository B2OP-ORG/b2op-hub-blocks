// The hub state a live-mode program reads (buttons, angles, battery, ports):
// kept in the editor from the hub's LIVE stream and copied into the program's
// runtime, which reads it without asking the hub.

import { LIVE_BUTTONS } from "../../device/protocol";
import type { LivePatch } from "../../device/drivers";
import type { PortDef } from "../../device/boards";
import type { RemoteType, RemoteValue } from "../../device/protocol";

/** A control of the editor's remote controller (`remote` module). */
export interface RemoteControl {
  id: number;
  name: string;
  type: RemoteType;
  value: RemoteValue;
  /** Date.now() of its last update from the controller (remote.age_ms). */
  at: number;
}

/** A hub.net message the hub received. */
export interface NetMessage {
  name: string;
  value: RemoteValue | null;
  sender: string;
}

export interface MirrorPort {
  /** False until the hub reported this port (then type is meaningful). */
  known: boolean;
  type: number;
  /** Mode → its latest values (only the device's active modes). */
  values: Record<number, number[]>;
}

export interface Mirror {
  /** Held buttons, bit 0 center … 4 right. */
  buttons: number;
  /** [pitch, yaw, roll] or null when not reported. */
  orientation: number[] | null;
  /** [mv, pct, state] or null. */
  battery: number[] | null;
  /** [ax, ay, az, gx, gy, gz, calibrated] or null. */
  motion: number[] | null;
  /** By port index (0..5 = A..F). */
  ports: MirrorPort[];
  /** The remote controller's controls (null: none live for this hub). */
  remote: RemoteControl[] | null;
}

/** What changed: sent to the runtime as it arrives. */
export interface MirrorPatch {
  buttons?: number;
  /** Buttons pressed since the last patch (callbacks). */
  presses?: string[];
  orientation?: number[];
  battery?: number[];
  motion?: number[];
  /** [port index, type] */
  portTypes?: [number, number][];
  /** [port index, mode, values] */
  portValues?: [number, number, number[]][];
  /** Every control of the remote controller, current values. */
  remote?: RemoteControl[];
  /** hub.net messages the hub received (delivered to the program, not kept). */
  net?: NetMessage[];
}

export const PORT_SLOTS = 6;

export function emptyMirror(): Mirror {
  return {
    buttons: 0, orientation: null, battery: null, motion: null, remote: null,
    ports: Array.from({ length: PORT_SLOTS }, () => ({ known: false, type: 0, values: {} })),
  };
}

/** Apply a patch in place. */
export function applyMirrorPatch(m: Mirror, p: MirrorPatch): void {
  if (p.buttons !== undefined) m.buttons = p.buttons;
  if (p.orientation) m.orientation = p.orientation;
  if (p.battery) m.battery = p.battery;
  if (p.motion) m.motion = p.motion;
  if (p.remote) m.remote = p.remote;
  for (const [i, type] of p.portTypes ?? []) {
    const port = m.ports[i];
    if (!port) continue;
    if (!port.known || port.type !== type) port.values = {};
    port.known = true;
    port.type = type;
  }
  for (const [i, mode, values] of p.portValues ?? []) {
    const port = m.ports[i];
    if (port) port.values[mode] = values;
  }
}

/** A live-facet patch (names) as a mirror patch (indexes). */
export function mirrorPatchOf(lp: LivePatch, ports: readonly PortDef[]): MirrorPatch {
  const idx = new Map(ports.map((p) => [p.name, p.idx]));
  const out: MirrorPatch = {};
  if (lp.buttons) out.buttons = LIVE_BUTTONS.reduce((m, b, i) => (lp.buttons![b] ? m | (1 << i) : m), 0);
  if (lp.buttonPresses?.length) out.presses = [...lp.buttonPresses];
  if (lp.orientation) out.orientation = [lp.orientation.pitch, lp.orientation.yaw, lp.orientation.roll];
  if (lp.battery) out.battery = [lp.battery.mv, lp.battery.pct, lp.battery.state ?? 0];
  if (lp.motion) out.motion = [...lp.motion.accel, ...lp.motion.gyro, lp.motion.calibrated ? 1 : 0];
  if (lp.portTypes) {
    out.portTypes = Object.entries(lp.portTypes).filter(([n]) => idx.has(n)).map(([n, type]) => [idx.get(n)!, type]);
  }
  if (lp.sensorValues) {
    out.portValues = Object.entries(lp.sensorValues)
      .filter(([n]) => idx.has(n))
      .map(([n, values]) => [idx.get(n)!, lp.sensorModes?.[n] ?? 0, values]);
  }
  return out;
}
