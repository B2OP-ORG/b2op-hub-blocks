import { useApp } from "../../state/store";
import { defaultDevice } from "../../run/runPlan";
import { t } from "../../i18n";

/**
 * Whether device actions (upload / run) on the default target (the active
 * device, or the only one connected) are possible now, and why not.
 */
export function useDeviceAvailability(): { canDevice: boolean; deviceHint: string | undefined } {
  return useApp((s) => {
    void s.devices; void s.activeDeviceKey;
    const key = defaultDevice();
    const d = key ? s.devices[key] : undefined;
    const h = hints();
    if (!d) return s.deviceOrder.length ? h.noActive : h.noHub;
    if (d.running) return h.running;
    if (d.transfer) return h.busy;
    return h.ok;
  });
}

type Availability = { canDevice: boolean; deviceHint: string | undefined };
// Created once, after the UI language is loaded (stable objects for the selector).
let cached: Record<"ok" | "noHub" | "noActive" | "running" | "busy", Availability> | null = null;
const hints = () => cached ??= {
  ok: { canDevice: true, deviceHint: undefined },
  noHub: { canDevice: false, deviceHint: t("hints.connectHub") },
  noActive: { canDevice: false, deviceHint: t("hints.pickHub") },
  running: { canDevice: false, deviceHint: t("hints.programRunning") },
  busy: { canDevice: false, deviceHint: t("hints.transferring") },
};
