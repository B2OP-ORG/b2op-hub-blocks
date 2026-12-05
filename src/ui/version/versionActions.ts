// Version index cache, switching, and the startup "new version" prompt.

import { create } from "zustand";
import {
  APP_VERSION, compareVersions, fetchVersionIndex, majorMinor, offeredUpdate, rememberCurrentIfUnset, skipVersion,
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

/** Open `v`, first explaining what happens to projects when it's an older major.minor. */
export async function chooseVersion(v: string) {
  if (v === APP_VERSION) return;
  if (compareVersions(majorMinor(v), majorMinor(APP_VERSION)) < 0) {
    const ok = await showConfirm(
      `Switch to older version ${v}?`,
      `Projects saved by ${majorMinor(APP_VERSION)} or later won't open in ${v}; it offers to switch back to a newer version for them. `
        + `Projects from ${majorMinor(v)} and earlier open and save as usual.`,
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
