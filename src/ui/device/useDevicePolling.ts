import { useEffect } from "react";
import { useApp } from "../../state/store";
import type { LiveFacet, LivePatch } from "../../device/drivers/types";

/** Write one live reading into the store. */
function applyLivePatch(p: LivePatch): void {
  const s = useApp.getState();
  if (p.battery) s.setBattery(p.battery.mv, p.battery.pct);
  if (p.buttons) s.setButtonState(p.buttons);
  if (p.orientation) s.setOrientation(p.orientation);
  for (const [port, t] of Object.entries(p.portTypes ?? {})) s.setDeviceType(port, t);
  for (const [port, v] of Object.entries(p.sensorValues ?? {})) s.setSensorValue(port, v);
}

/**
 * While live mode is on, run the device's live poller into the store: one
 * round, then `live.intervalMs` pause, until unmounted / disabled.
 */
export function useDevicePolling(live: LiveFacet | undefined, liveMode: boolean) {
  useEffect(() => {
    if (!live || !liveMode) return;
    let alive = true;
    let timer: ReturnType<typeof setTimeout>;
    const poller = live.createPoller();
    const isAlive = () => alive;

    async function loop() {
      try { await poller.poll(applyLivePatch, isAlive); } catch { /* keep polling */ }
      if (alive) timer = setTimeout(loop, live!.intervalMs);
    }
    void loop();

    return () => {
      alive = false;
      clearTimeout(timer);
    };
  }, [live, liveMode]);
}
