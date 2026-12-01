import { useEffect } from "react";
import { useApp } from "../../state/store";

/**
 * While live mode is on, run a device's live poller into its session: one
 * round, then `live.intervalMs` pause, until unmounted / disabled. Only the
 * inspected device is polled (BLE bandwidth).
 */
export function useDevicePolling(deviceKey: string | null, liveMode: boolean) {
  const live = useApp((s) => (deviceKey ? s.devices[deviceKey]?.handle.live : undefined));
  useEffect(() => {
    if (!deviceKey || !live || !liveMode) return;
    let alive = true;
    let timer: ReturnType<typeof setTimeout>;
    const poller = live.createPoller();
    const isAlive = () => alive && !!useApp.getState().devices[deviceKey];

    async function loop() {
      try {
        await poller.poll((patch) => useApp.getState().patchLive(deviceKey!, patch), isAlive);
      } catch { /* keep polling */ }
      if (isAlive()) timer = setTimeout(loop, live!.intervalMs);
    }
    void loop();

    return () => {
      alive = false;
      clearTimeout(timer);
    };
  }, [deviceKey, live, liveMode]);
}
