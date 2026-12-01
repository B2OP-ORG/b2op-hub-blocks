// Derived device state shared by UI and run code.

import { displayLabel } from "../../device/drivers/identity";
import type { AppState } from "./types";
import type { DeviceSession } from "./devicesSlice";

/** Connected devices in connect order. */
export function sessionList(s: AppState): DeviceSession[] {
  return s.deviceOrder.map((k) => s.devices[k]).filter(Boolean);
}

export function activeSession(s: AppState): DeviceSession | undefined {
  return s.activeDeviceKey ? s.devices[s.activeDeviceKey] : undefined;
}

/** Whether any connected device runs a program. */
export function anyRunning(s: AppState): boolean {
  return s.deviceOrder.some((k) => s.devices[k]?.running);
}

/** Identity fields used for labels (connected sessions + known devices). */
function labelPeers(s: AppState) {
  const peers = sessionList(s).map((d) => ({ friendlyName: d.friendlyName, transportName: d.handle.identity.transportName, chipId: d.handle.identity.chipId }));
  for (const k of s.knownDevices) {
    if (!s.devices[k.key]) peers.push({ friendlyName: k.friendlyName, transportName: k.transportName, chipId: k.chipId });
  }
  return peers;
}

/** Display name of a connected or known device ("Rex", or "Rex ·44AA" when names clash). */
export function deviceLabel(s: AppState, key: string): string {
  const d = s.devices[key];
  const k = s.knownDevices.find((x) => x.key === key);
  const id = d
    ? { friendlyName: d.friendlyName, transportName: d.handle.identity.transportName, chipId: d.handle.identity.chipId }
    : k ? { friendlyName: k.friendlyName, transportName: k.transportName, chipId: k.chipId } : null;
  if (!id) return key;
  return displayLabel(id, labelPeers(s).filter((p) => p.chipId !== id.chipId || p.friendlyName !== id.friendlyName));
}
