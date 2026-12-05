// Which hub runs which file of the active project ("Rex runs a.py").

import { Check, FileCode2, X } from "lucide-react";
import { deviceLabel, useApp } from "../../state/store";
import type { MultiFileProject, UnassignedEntry } from "../../project/format";
import { bindingOf, chipIdOfKey, keyOfChip } from "../../project/hubBindings";
import { isRemoteFile } from "../../remote/layout";
import { isSceneFile } from "../../scene/project";
import { runnableKeys } from "../../run/runPlan";
import { openContextMenu, openMenuAt, type MenuItem } from "../components/menuStore";
import { showAlert, showList } from "../dialog";
import { t } from "../../i18n";

/** Files of `p` a hub can run (Python, not controller layouts / scenes / images). */
export function runnableEntries(p: Pick<MultiFileProject, "files">): string[] {
  return p.files.filter((f) => !f.asset && f.name.endsWith(".py") && !isRemoteFile(f.name) && !isSceneFile(f)).map((f) => f.name);
}

/** Name of a bound hub: its label when connected / known, else the saved name, else its chip id's end. */
export function hubName(chipId: string): string {
  const s = useApp.getState();
  const key = keyOfChip(chipId);
  if (s.devices[key] || s.knownDevices.some((k) => k.key === key)) return deviceLabel(s, key);
  return bindingOf(s.mfp, chipId)?.name ?? `…${chipId.slice(-4)}`;
}

/** Bind a connected device to `entry` (null: unbind). */
export function bindDevice(deviceKey: string, entry: string | null): void {
  const chipId = chipIdOfKey(deviceKey);
  if (!chipId) return;
  const st = useApp.getState();
  st.bindHub(chipId, entry, st.devices[deviceKey]?.friendlyName || undefined);
}

/**
 * Menu of the files a hub (chip id) can run, below `at` (an element, or a
 * point); the current one is checked. Unbinding is the last item.
 */
export function hubFileMenu(at: HTMLElement | { clientX: number; clientY: number }, chipId: string): void {
  const st = useApp.getState();
  const cur = bindingOf(st.mfp, chipId)?.entry;
  const key = keyOfChip(chipId);
  const set = (entry: string | null) => (st.devices[key] ? bindDevice(key, entry) : st.bindHub(chipId, entry));
  const entries = runnableEntries(st.mfp);
  const items: MenuItem[] = entries.map((e) => ({
    label: e, icon: e === cur ? <Check size={13} /> : <FileCode2 size={13} />, onSelect: () => set(e),
  }));
  if (cur && !entries.includes(cur)) items.unshift({ label: t("hubs.missingFile", { file: cur }), icon: <Check size={13} />, disabled: true, onSelect: () => {} });
  if (!entries.length) items.push({ label: t("hubs.noRunnable"), disabled: true, onSelect: () => {} });
  if (cur) items.push("separator", { label: t("hubs.unbind"), icon: <X size={13} />, hint: t("hubs.unbindHint"), onSelect: () => set(null) });
  if (at instanceof HTMLElement) openMenuAt(at, items);
  else openContextMenu(at, items);
}

/** Pick a hub to run `entry` (explorer: "Run on hub…" / unassigned files). Returns whether one was bound. */
export async function bindFileToHubFlow(entry: string): Promise<boolean> {
  const st = useApp.getState();
  const keys = runnableKeys().filter((k) => chipIdOfKey(k));
  const away = st.mfp.hubs.filter((h) => !keys.includes(keyOfChip(h.chipId)));
  if (!keys.length && !away.length) {
    await showAlert(t("storage.noHubTitle"), t("hubs.connectFirst", { file: entry }));
    return false;
  }
  const detailOf = (chipId: string, connected: boolean) => {
    const b = bindingOf(st.mfp, chipId);
    const runs = b ? (b.entry === entry ? t("hubs.runsItAlready") : t("hubs.runsNow", { file: b.entry })) : t("hubs.notInProject");
    return connected ? runs : `${runs} · ${t("hubs.notConnected")}`;
  };
  const choice = await showList(t("hubs.whichHubRuns", { file: entry }), [
    ...keys.map((k) => ({ value: chipIdOfKey(k)!, label: deviceLabel(st, k), detail: detailOf(chipIdOfKey(k)!, true), current: bindingOf(st.mfp, chipIdOfKey(k))?.entry === entry })),
    ...away.map((h) => ({ value: h.chipId, label: hubName(h.chipId), detail: detailOf(h.chipId, false), current: h.entry === entry })),
  ], t("hubs.whichHubBody"));
  if (choice === null) return false;
  const key = keyOfChip(choice);
  if (useApp.getState().devices[key]) bindDevice(key, entry);
  else useApp.getState().bindHub(choice, entry);
  return true;
}

/** Give a file of an old role a hub; it leaves the waiting list once bound. */
export async function assignUnassignedFlow(u: UnassignedEntry): Promise<void> {
  if (!(await bindFileToHubFlow(u.entry))) return;
  dismissUnassigned(u);
}

/** Drop a file of an old role from the waiting list. */
export function dismissUnassigned(u: UnassignedEntry): void {
  const st = useApp.getState();
  st.setHubs(st.mfp.hubs, (st.mfp.unassigned ?? []).filter((x) => x !== u));
}
