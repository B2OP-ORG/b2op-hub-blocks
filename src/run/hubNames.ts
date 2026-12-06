// Keeps the names saved with hub bindings (MultiFileProject.hubs[].name) in
// step with the hubs: when a bound hub is connected (or renamed) under another
// friendly name, the active project's binding takes the new name. The name is
// what the Devices tab shows while the hub is away, and what messages use to
// address it. It also feeds the message blocks' hub list (blocks/netHubs.ts).

import { useApp } from "../state/store";
import { bindingOf, chipIdOfKey } from "../project/hubBindings";
import { setProjectHubNames } from "../blocks/netHubs";

function sync(): void {
  const s = useApp.getState();
  // Message blocks offer the project's hubs and the connected ones as targets.
  setProjectHubNames([...s.mfp.hubs.map((h) => h.name ?? ""), ...Object.values(s.devices).map((d) => d.friendlyName)]);
  for (const d of Object.values(s.devices)) {
    const chipId = chipIdOfKey(d.key);
    const b = bindingOf(s.mfp, chipId);
    if (b && d.friendlyName && b.name !== d.friendlyName) s.bindHub(b.chipId, b.entry, d.friendlyName);
  }
}

let started = false;

export function startHubNameSync(): void {
  if (started) return;
  started = true;
  sync();
  useApp.subscribe((s, prev) => {
    if (s.devices !== prev.devices || s.mfp.id !== prev.mfp.id || s.mfp.hubs !== prev.mfp.hubs) sync();
  });
}
