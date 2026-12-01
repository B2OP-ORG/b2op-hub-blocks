// Device keys and display names.

import type { DeviceIdentity } from "./types";

let fallbackCounter = 0;

/**
 * Stable key of a device: the chip id when the device reports one (same hub
 * → same key over any link, across sessions), else the transport id, else a
 * per-session counter. Upload records and role bindings are keyed by it.
 */
export function deviceKey(id: DeviceIdentity, transportKind: string): string {
  if (id.chipId) return `chip:${id.chipId}`;
  if (id.transportId) return id.transportId;
  return `${transportKind}#${++fallbackCounter}`;
}

/** Name shown for a device: its friendly name, else what the transport calls it. */
export function baseLabel(id: Pick<DeviceIdentity, "friendlyName" | "transportName">): string {
  return id.friendlyName || id.transportName || "Device";
}

/**
 * Display label among `others` (other connected / known devices): when another
 * device shows the same name, the last 4 chip-id digits are appended ("Rex ·EEFF").
 */
export function displayLabel(
  id: Pick<DeviceIdentity, "friendlyName" | "transportName" | "chipId">,
  others: ReadonlyArray<Pick<DeviceIdentity, "friendlyName" | "transportName" | "chipId">> = [],
): string {
  const label = baseLabel(id);
  const clash = others.some((o) => o !== id && baseLabel(o) === label && o.chipId !== id.chipId);
  return clash && id.chipId ? `${label} ·${id.chipId.slice(-4)}` : label;
}
