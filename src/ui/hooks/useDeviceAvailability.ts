import { useApp } from "../../state/store";
import { defaultDevice } from "../../run/runPlan";

/**
 * Whether device actions (upload / run) on the default target (the active
 * device, or the only one connected) are possible now, and why not.
 */
export function useDeviceAvailability(): { canDevice: boolean; deviceHint: string | undefined } {
  return useApp((s) => {
    void s.devices; void s.activeDeviceKey;
    const key = defaultDevice();
    const d = key ? s.devices[key] : undefined;
    if (!d) return s.deviceOrder.length ? NO_ACTIVE : NO_HUB;
    if (d.running) return RUNNING;
    if (d.transfer) return BUSY;
    return OK;
  });
}

const OK = { canDevice: true, deviceHint: undefined };
const NO_HUB = { canDevice: false, deviceHint: "connect a hub" };
const NO_ACTIVE = { canDevice: false, deviceHint: "pick a hub in Devices" };
const RUNNING = { canDevice: false, deviceHint: "program running" };
const BUSY = { canDevice: false, deviceHint: "transfer in progress" };
