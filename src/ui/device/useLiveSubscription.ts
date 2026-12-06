import { useEffect } from "react";
import { useApp } from "../../state/store";

/**
 * While mounted with a device key, subscribe to the device's live readings
 * into its session: the hub streams changes (LIVE WATCH) or is polled (older
 * firmware). Unmount / null key stops it. The Inspector only mounts this for
 * the device it shows, while its Live section is open.
 */
export function useLiveSubscription(deviceKey: string | null): void {
  const live = useApp((s) => (deviceKey ? s.devices[deviceKey]?.handle.live : undefined));
  useEffect(() => {
    if (!deviceKey || !live) return;
    return live.subscribe((patch) => {
      if (useApp.getState().devices[deviceKey]) useApp.getState().patchLive(deviceKey, patch);
    });
  }, [deviceKey, live]);
}
