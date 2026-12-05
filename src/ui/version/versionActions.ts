// Version index cache, switching, and the startup "new version" prompt.

import { create } from "zustand";
import {
  APP_VERSION, compareVersions, fetchVersionIndex, offeredUpdate, rememberCurrentIfUnset, skipVersion,
  switchToVersion, versioned, type VersionIndex,
} from "../../version/versions";
import { showChoice, showConfirm } from "../dialog";

/** Last fetched server version index. */
export const useVersions = create<{ index: VersionIndex | null }>(() => ({ index: null }));

export async function refreshIndex(): Promise<VersionIndex | null> {
  const index = await fetchVersionIndex();
  if (index) useVersions.setState({ index });
  return index ?? useVersions.getState().index;
}

/** Open `v`, asking first when it's older than this build (its storage format may be older). */
export async function chooseVersion(v: string) {
  if (v === APP_VERSION) return;
  if (compareVersions(v, APP_VERSION) < 0) {
    const ok = await showConfirm(
      `Switch to older version ${v}?`,
      "Older versions may not read projects or settings saved by a newer version. Download important projects as .zip first.",
      { confirmLabel: `Open ${v}` },
    );
    if (!ok) return;
  }
  switchToVersion(v);
}

/**
 * On startup: remember this version if the loader didn't, and offer a newer
 * deployed version (Switch / Stay / Skip it).
 */
export async function checkForNewVersion() {
  if (!versioned()) return;
  rememberCurrentIfUnset();
  const index = await refreshIndex();
  const v = index && offeredUpdate(index);
  if (!v) return;
  const choice = await showChoice(
    "New editor version",
    `Version ${v} is available (you're on ${APP_VERSION}). Your choice is remembered; switch versions any time from the version button above the side panel.`,
    [
      { value: "skip", label: `Skip ${v}` },
      { value: "stay", label: `Stay on ${APP_VERSION}` },
      { value: "switch", label: `Switch to ${v}`, kind: "primary" },
    ],
    "stay",
  );
  if (choice === "switch") switchToVersion(v);
  else if (choice === "skip") skipVersion(v);
}
